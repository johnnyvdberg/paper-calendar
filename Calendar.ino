#include "GxEPD2_BW.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <driver/rtc_io.h>
#include <esp_task_wdt.h>
#include <sys/time.h>
#include "Layout.h"    // everything drawn on screen; preview it with tools/screenshot
#include "Schedule.h"  // when to wake up next
#include "secrets.h"   // WIFI_SSID, WIFI_PASSWORD, CALENDAR_URL (see secrets.example.h)

// ---- Settings -------------------------------------------------------------

// Local time zone as a POSIX TZ string. Must match the Apps Script project's time zone.
// Europe/Amsterdam: "CET-1CEST,M3.5.0,M10.5.0/3". Others: see the README.
#ifndef TIMEZONE
#define TIMEZONE "CET-1CEST,M3.5.0,M10.5.0/3"
#endif

#define PEAK_MAX_SLEEP_S 300    // peak hours: check for calendar changes at least this often
#define NIGHT_START_HOUR 22     // at night, sleep through...
#define NIGHT_END_HOUR 7        // ...until this hour (or the next meeting, if earlier)
#define MIN_SLEEP_S 15          // shortest nap
#define MAX_SLEEP_S (12 * 3600) // longest nap
#define RETRY_SLEEP_S 60        // after a failed fetch
#define NO_WIFI_SLEEP_S 300     // when Wi-Fi can't be reached
#define BACKOFF_SLEEP_S 3600    // after MAX_CRASHES crashes in a row
#define MAX_CRASHES 10

#define CPU_MHZ 80                    // lowest speed Wi-Fi works at; saves power while awake
#define WIFI_FAST_TIMEOUT_MS 3000     // reconnect using the saved channel, access point and IP
#define WIFI_TIMEOUT_MS 10000         // regular connect (scan + DHCP)
#define DHCP_REFRESH_S (6 * 3600)     // re-run DHCP this often so the router keeps our IP lease
#define STRONG_SIGNAL_DBM -60         // at or above this, transmit at lower power
#define uS_TO_S_FACTOR 1000000ULL

// ---- Pins (Elecrow CrowPanel 4.2", see HARDWARE.md) -------------------------

#define PWR 7
#define BUSY 48
#define RES 47
#define DC 46
#define CS 45

#define MENU_KEY GPIO_NUM_2
#define EXIT_KEY GPIO_NUM_1
#define ROTARY_UP GPIO_NUM_6
#define ROTARY_DOWN GPIO_NUM_4
#define ROTARY_PRESS GPIO_NUM_5

// Buttons that wake the board and refresh the screen
const gpio_num_t wakeButtons[] = {MENU_KEY, EXIT_KEY, ROTARY_PRESS};

// ---- State ----------------------------------------------------------------

esp_task_wdt_config_t twdt_config = {
  .timeout_ms = 60000,
  .idle_core_mask = (1 << CONFIG_FREERTOS_NUMBER_OF_CORES) - 1,  // Bitmask of all cores
  .trigger_panic = true,
};

GxEPD2_BW<GxEPD2_420_GYE042A87, GxEPD2_420_GYE042A87::HEIGHT> epd(GxEPD2_420_GYE042A87(CS, DC, RES, BUSY));

// Kept in RTC memory, which survives deep sleep (but not a power cut or reset)
RTC_DATA_ATTR uint32_t shownFingerprint;  // what is on screen now, see layout::fingerprint()
RTC_DATA_ATTR bool screenDrawn;
RTC_DATA_ATTR int crashes;
RTC_DATA_ATTR struct {
  bool valid;
  uint8_t bssid[6];
  int32_t channel;
  uint32_t ip, gateway, subnet, dns;
  int8_t rssi;
  time_t dhcpAt;  // when DHCP last ran (0 = before the clock was set)
} wifiCache;

JsonDocument doc;

// Pictures for the idle and meeting screens, picked at random for each redraw
int idleImage;
int meetingImage;

WiFiClientSecure client;
HTTPClient http;

// ---- Helpers --------------------------------------------------------------

void updateScreen(const void* pv) {
  epd.setFullWindow();
  layout::drawCalendar(epd, doc.as<JsonVariantConst>(), idleImage, meetingImage);
}

void epdPower(int state) {
  pinMode(PWR, OUTPUT);
  digitalWrite(PWR, state);
}

bool clockIsSet() {
  return time(nullptr) > 1700000000;  // after 2023
}

// Arms the wake-up buttons. A button only counts if it reads HIGH (not pressed) right
// now, so a stuck or differently wired button can't keep waking the board.
void enableButtonWake() {
  uint64_t mask = 0;
  for (gpio_num_t pin : wakeButtons) {
    pinMode(pin, INPUT_PULLUP);
    delayMicroseconds(50);
    bool idleHigh = digitalRead(pin) == HIGH;
    Serial.printf("Button GPIO %d idle %s\n", pin, idleHigh ? "HIGH" : "LOW (not used for wake-up)");
    if (!idleHigh) continue;
    mask |= 1ULL << pin;
    rtc_gpio_pullup_en(pin);
    rtc_gpio_pulldown_dis(pin);
  }
  if (mask) {
    esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);  // keeps the pull-ups on in sleep
    esp_sleep_enable_ext1_wakeup(mask, ESP_EXT1_WAKEUP_ANY_LOW);
  }
}

void deepSleep(uint32_t seconds) {
  seconds = constrain(seconds, MIN_SLEEP_S, MAX_SLEEP_S);
  enableButtonWake();
  Serial.printf("Awake for %lu ms. Sleeping for %u seconds\n", millis(), (unsigned)seconds);
  Serial.flush();
  esp_sleep_enable_timer_wakeup(seconds * uS_TO_S_FACTOR);
  esp_deep_sleep_start();
}

bool waitForWiFi(uint32_t timeoutMs) {
  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED) {
    if (millis() - start > timeoutMs) return false;
    delay(10);
  }
  return true;
}

// Connects to Wi-Fi. Tries a fast reconnect with what worked last time (channel,
// access point, IP address); falls back to a regular connect with DHCP.
bool connectWiFi() {
  WiFi.persistent(false);  // don't write the credentials to flash on every wake
  WiFi.mode(WIFI_STA);

  bool dhcpDue = !clockIsSet() || wifiCache.dhcpAt == 0 || time(nullptr) - wifiCache.dhcpAt > DHCP_REFRESH_S;
  if (wifiCache.valid && !dhcpDue) {
    if (wifiCache.rssi >= STRONG_SIGNAL_DBM) WiFi.setTxPower(WIFI_POWER_11dBm);
    WiFi.config(IPAddress(wifiCache.ip), IPAddress(wifiCache.gateway), IPAddress(wifiCache.subnet), IPAddress(wifiCache.dns));
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD, wifiCache.channel, wifiCache.bssid);
    if (waitForWiFi(WIFI_FAST_TIMEOUT_MS)) {
      Serial.printf("Wi-Fi fast reconnect in %lu ms\n", millis());
      wifiCache.rssi = WiFi.RSSI();
      return true;
    }
    Serial.println("Fast reconnect failed, doing a full connect");
    WiFi.disconnect();
  }

  wifiCache.valid = false;
  WiFi.setTxPower(WIFI_POWER_19_5dBm);
  WiFi.config(INADDR_NONE, INADDR_NONE, INADDR_NONE);  // DHCP
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  if (!waitForWiFi(WIFI_TIMEOUT_MS)) return false;

  Serial.printf("Wi-Fi connected in %lu ms, IP %s, RSSI %d dBm\n", millis(), WiFi.localIP().toString().c_str(), WiFi.RSSI());
  memcpy(wifiCache.bssid, WiFi.BSSID(), 6);
  wifiCache.channel = WiFi.channel();
  wifiCache.ip = WiFi.localIP();
  wifiCache.gateway = WiFi.gatewayIP();
  wifiCache.subnet = WiFi.subnetMask();
  wifiCache.dns = WiFi.dnsIP();
  wifiCache.rssi = WiFi.RSSI();
  wifiCache.dhcpAt = clockIsSet() ? time(nullptr) : 0;
  wifiCache.valid = true;
  return true;
}

// Days since 1970-01-01 for a calendar date (proleptic Gregorian)
long daysFromCivil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  long era = (y >= 0 ? y : y - 399) / 400;
  unsigned yoe = (unsigned)(y - era * 400);
  unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + (long)doe - 719468;
}

// Sets the clock from an HTTP Date header, e.g. "Mon, 14 Dec 2026 10:00:00 GMT"
bool setClockFromHttpDate(const String& date) {
  struct tm tm = {};
  if (!strptime(date.c_str(), "%a, %d %b %Y %H:%M:%S", &tm)) return false;
  time_t utc = daysFromCivil(tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday) * 86400L
               + tm.tm_hour * 3600L + tm.tm_min * 60L + tm.tm_sec;
  struct timeval tv = {utc, 0};
  settimeofday(&tv, nullptr);
  return true;
}

String getCalendar() {
  client.setInsecure();
  client.setTimeout(20000);  // 20 seconds

  const char* headerKeys[] = {"Date"};
  http.begin(client, CALENDAR_URL);
  http.collectHeaders(headerKeys, 1);
  http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
  http.setConnectTimeout(10000);
  http.setTimeout(20000);

  int httpCode = http.GET();

  String payload = "";

  if (httpCode > 0) {
    Serial.printf("[HTTPS] GET... code: %d in %lu ms\n", httpCode, millis());
    payload = http.getString();
    if (!setClockFromHttpDate(http.header("Date"))) Serial.println("No usable Date header");
  } else {
    Serial.printf("[HTTPS] GET... failed, error: %s\n", http.errorToString(httpCode).c_str());
  }
  http.end();

  return payload;
}

// ---- Main -----------------------------------------------------------------

void setup() {
  setCpuFrequencyMhz(CPU_MHZ);
  Serial.begin(115200);
  setenv("TZ", TIMEZONE, 1);
  tzset();

  // Back off for an hour after repeated crashes. Waking from deep sleep resets the count.
  esp_reset_reason_t reason = esp_reset_reason();
  if (reason == ESP_RST_WDT || reason == ESP_RST_TASK_WDT || reason == ESP_RST_PANIC) {
    crashes++;
    Serial.printf("Crash detected. Consecutive count: %d\n", crashes);
  } else {
    crashes = 0;
  }
  if (crashes >= MAX_CRASHES) {
    Serial.println("Too many crashes in a row. Backing off.");
    deepSleep(BACKOFF_SLEEP_S);
  }

  bool buttonWake = esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT1;
  if (buttonWake) {
    Serial.printf("Woken by button (GPIO mask 0x%llx)\n", esp_sleep_get_ext1_wakeup_status());
  }

  // Watchdog: restarts the board if anything below hangs
  esp_task_wdt_deinit();  // watchdog is enabled by default
  esp_task_wdt_init(&twdt_config);
  esp_task_wdt_add(NULL);

  if (!connectWiFi()) {
    Serial.println("Wi-Fi not available");
    deepSleep(NO_WIFI_SLEEP_S);
  }

  String jsonResponse = getCalendar();
  if (jsonResponse.length() == 0) {
    Serial.println("Empty response. Keeping the current screen.");
    deepSleep(RETRY_SLEEP_S);
  }

  DeserializationError error = deserializeJson(doc, jsonResponse);
  if (error) {
    Serial.printf("deserializeJson() failed: %s\n", error.c_str());
    deepSleep(RETRY_SLEEP_S);
  }

  // The backend reports failures as {"status":"error","message":...}; keep the current screen and retry later
  if (doc["status"] == "error" || !doc["hash"].is<const char*>()) {
    Serial.printf("Calendar backend error: %s\n", doc["message"] | "(no message)");
    deepSleep(RETRY_SLEEP_S);
  }

  if (wifiCache.valid && wifiCache.dhcpAt == 0 && clockIsSet()) wifiCache.dhcpAt = time(nullptr);

  // How long to sleep afterwards
  uint32_t sleepSeconds;
  if (clockIsSet()) {
    time_t now = time(nullptr);
    struct tm local;
    localtime_r(&now, &local);
    schedule::Config config = {PEAK_MAX_SLEEP_S, NIGHT_START_HOUR, NIGHT_END_HOUR, MIN_SLEEP_S, MAX_SLEEP_S};
    sleepSeconds = schedule::sleepSeconds(doc.as<JsonVariantConst>(), local, config);
    Serial.printf("Local time %02d:%02d:%02d\n", local.tm_hour, local.tm_min, local.tm_sec);
  } else {
    // No clock: fall back to the backend's suggestion
    bool isOffpeak = doc["isOffpeak"] | false;
    sleepSeconds = isOffpeak ? (doc["sleepSeconds"] | 1800) : RETRY_SLEEP_S;
  }

  // Only redraw if the screen would look different (or a button asked for it)
  uint32_t fingerprint = layout::fingerprint(doc.as<JsonVariantConst>());
  if (screenDrawn && fingerprint == shownFingerprint && !buttonWake) {
    Serial.println("Screen unchanged, skipping redraw");
    deepSleep(sleepSeconds);
  }

  Serial.println(buttonWake ? "Button pressed, redrawing" : "Screen changed, redrawing");
  idleImage = esp_random() % epd_bitmap_allArray_LEN;
  meetingImage = esp_random() % epd_bitmap_meetingArray_LEN;

  WiFi.disconnect(true);  // radio off while the panel refreshes
  esp_task_wdt_reset();
  epdPower(HIGH);
  // initial=false: the sketch always writes the whole image and does a full refresh, so
  // GxEPD2's extra clear-to-white refresh (which initial=true adds) is just wasted power
  epd.init(115200, false, 50, false);
  epd.drawPaged(updateScreen, 0);
  epdPower(LOW);

  shownFingerprint = fingerprint;
  screenDrawn = true;
  deepSleep(sleepSeconds);
}

void loop() {
  // Never reached: setup() always ends in deep sleep
}

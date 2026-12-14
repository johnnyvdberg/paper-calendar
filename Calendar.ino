#include "GxEPD2_BW.h"
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "Layout.h"  // everything drawn on screen; preview it with tools/screenshot
#include "secrets.h"  // WIFI_SSID, WIFI_PASSWORD, CALENDAR_URL (see secrets.example.h)
#include <esp_task_wdt.h>

#define uS_TO_S_FACTOR 1000000ULL /* Conversion factor for micro seconds to seconds */
#define MIN_SLEEP_S 60     /* Shortest nap between calendar checks */
#define MAX_SLEEP_S 1800   /* Longest nap (off-peak) */
#define RETRY_SLEEP_S 60   /* Nap after a failed fetch */

#define PWR 7
#define BUSY 48
#define RES 47
#define DC 46
#define CS 45

#define HOME_KEY GPIO_NUM_2
#define EXIT_KEY GPIO_NUM_1
#define PREV_KEY GPIO_NUM_6
#define NEXT_KEY GPIO_NUM_4
#define OK_KEY GPIO_NUM_5

esp_task_wdt_config_t twdt_config = {
  .timeout_ms = 60000,
  .idle_core_mask = (1 << CONFIG_FREERTOS_NUMBER_OF_CORES) - 1,  // Bitmask of all cores
  .trigger_panic = true,
};


GxEPD2_BW<GxEPD2_420_GYE042A87, GxEPD2_420_GYE042A87::HEIGHT> epd(GxEPD2_420_GYE042A87(CS, DC, RES, BUSY));

RTC_DATA_ATTR char hash[33];
RTC_DATA_ATTR int resets;

const char* ssid = WIFI_SSID;
const char* password = WIFI_PASSWORD;
const char* serverPath = CALENDAR_URL;

bool halted = false;

JsonDocument doc;

// Pictures for the idle and meeting screens, picked at random for each redraw
int idleImage;
int meetingImage;

WiFiClientSecure client;
HTTPClient http;

void updateScreen(const void* pv) {
  epd.setFullWindow();
  layout::drawCalendar(epd, doc.as<JsonVariantConst>(), idleImage, meetingImage);
}

void epdPower(int state) {
  pinMode(PWR, OUTPUT);
  digitalWrite(PWR, state);
}

void setup() {
  Serial.begin(115200);

  // halted after 10 sequential failures
  esp_reset_reason_t reason = esp_reset_reason();
  if (reason == ESP_RST_WDT || reason == ESP_RST_TASK_WDT || reason == ESP_RST_PANIC) {
    resets++;
    Serial.printf("Watchdog reset detected. Consecutive count: %d\n", resets);
  } else {
    resets = 0;
  }

  if (resets >= 10) {
    halted = true;
  }

  // INIT Watchdog to prevent funny business
  esp_task_wdt_deinit();  // watchdog is enabled by default
  esp_task_wdt_init(&twdt_config);
  esp_task_wdt_add(NULL);

  WiFi.begin(ssid, password);
  Serial.println("Connecting");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("");
  Serial.print("Connected to WiFi network with IP Address: ");
  Serial.println(WiFi.localIP());

  epd.init(115200, true, 50, false);
}

void initButtons() {
  pinMode(HOME_KEY, INPUT);
  pinMode(EXIT_KEY, INPUT);
  pinMode(PREV_KEY, INPUT);
  pinMode(NEXT_KEY, INPUT);
  pinMode(OK_KEY, INPUT);
}

String getCalendar() {
  client.setInsecure();
  client.setTimeout(20000);  // 20 seconds

  http.begin(client, serverPath);
  http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
  http.setConnectTimeout(10000);
  http.setTimeout(20000);

  int httpCode = http.GET();

  String payload = "";

  if (httpCode > 0) {
    Serial.printf("[HTTPS] GET... code: %d\n", httpCode);
    payload = http.getString();
  } else {
    Serial.printf("[HTTPS] GET... failed, error: %s\n", http.errorToString(httpCode).c_str());
  }
  http.end();

  return payload;
}


void loop() {
  if (halted) {
    Serial.println("Too many resets. Halting progress");
    delay(20000);
  }

  if (WiFi.status() == WL_CONNECTED) {
    String jsonResponse = getCalendar();

    if (jsonResponse.length() == 0) {
      Serial.println("getCalendar returned an empty response. Skipping JSON deserialization and screen update.");
      deepSleep(RETRY_SLEEP_S);
    }

    doc.clear();
    DeserializationError error = deserializeJson(doc, jsonResponse);

    if (error) {
      Serial.print(F("deserializeJson() failed: "));
      Serial.println(error.f_str());
      deepSleep(RETRY_SLEEP_S);
    }

    // The backend reports failures as {"status":"error","message":...}; keep the current screen and retry later
    if (doc["status"] == "error" || !doc["hash"].is<const char*>()) {
      Serial.print("Calendar backend error: ");
      Serial.println(doc["message"].as<const char*>());
      deepSleep(RETRY_SLEEP_S);
    }

    bool isOffpeak = doc["isOffpeak"].as<bool>();
    // The backend says how long to sleep so off-peak naps end at the next meeting, 08:00 or midnight
    uint32_t sleepSeconds = doc["sleepSeconds"] | (isOffpeak ? MAX_SLEEP_S : RETRY_SLEEP_S);

    String lastHash = doc["hash"].as<String>();

    // Check if the hash has changed, or if it's an initial load (empty hash)
    if (strcmp(lastHash.c_str(), hash) == 0 && lastHash.length() > 0) {
      Serial.println("Skipping render as calendar hasn't changed");
      Serial.println(ESP.getFreeHeap());
      deepSleep(sleepSeconds);
    } else {
      Serial.println("Calendar changed or initial load, updating screen");
      strncpy(hash, lastHash.c_str(), sizeof(hash) - 1);
      hash[sizeof(hash) - 1] = '\0';  // Ensure null-termination
    }

    idleImage = esp_random() % epd_bitmap_allArray_LEN;
    meetingImage = esp_random() % epd_bitmap_meetingArray_LEN;

    esp_task_wdt_reset();
    epdPower(HIGH);
    epd.drawPaged(updateScreen, 0);
    epdPower(LOW);
    deepSleep(sleepSeconds);
  }
}

void deepSleep(uint32_t seconds) {
  seconds = constrain(seconds, MIN_SLEEP_S, MAX_SLEEP_S);
  Serial.printf("Sleeping for %u seconds\n", (unsigned)seconds);
  esp_task_wdt_reset();
  delay(1000);
  esp_sleep_enable_timer_wakeup(seconds * uS_TO_S_FACTOR);
  esp_deep_sleep_start();
}


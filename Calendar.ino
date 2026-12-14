#include "GxEPD2_BW.h"
#include <Fonts/FreeSansBold9pt7b.h>
#include <Fonts/FreeMonoBold9pt7b.h>
#include <Fonts/FreeSerifBoldItalic12pt7b.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include "images.h"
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
#define W 400
#define H 300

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

const int xOffset = 16;
const int lineHeight = 28;
bool halted = false;

StaticJsonDocument<4096> doc;

JsonVariant todayEvents;
JsonVariant tomorrowEvents;
JsonVariant activeEvent;

String todayLabel;
String tomorrowLabel;

WiFiClientSecure client;
HTTPClient http;

void drawActiveMeeting() {
  epd.setTextColor(GxEPD_BLACK);
  epd.setFont(&FreeSerifBoldItalic12pt7b);
  String activeEventLabel = activeEvent["summary"].as<String>();
  String start = activeEvent["start"].as<String>();
  String end = activeEvent["end"].as<String>();
  String timeRange = start + " - " + end;

  epd.fillRect(0, 0, W, 80, GxEPD_BLACK);
  printTruncatedText(16, 40, activeEventLabel.c_str(), 320, GxEPD_WHITE);
  epd.setFont(&FreeMonoBold9pt7b);
  printTruncatedText(16, 68, timeRange.c_str(), 320, GxEPD_WHITE);

  int randomNumber = (int)((esp_random() / (double)UINT32_MAX) * epd_bitmap_meetingArray_LEN);
  epd.drawInvertedBitmap(0, 80, epd_bitmap_meetingArray[randomNumber], 400, 195, GxEPD_BLACK);
}

void drawIdle() {
  int randomNumber = (int)((esp_random() / (double)UINT32_MAX) * epd_bitmap_allArray_LEN);
  epd.drawInvertedBitmap(0, 0, epd_bitmap_allArray[randomNumber], 400, 300, GxEPD_BLACK);
  epd.drawFastHLine(0, H - 1, W, GxEPD_WHITE);
}

void drawItems() {
  int todayTitleOffset = 32;
  int tomorrowTitleOffset = todayTitleOffset + (lineHeight * (todayEvents.is<JsonArray>() ? todayEvents.size() : 0)) + 32;
  bool hasTomorrowEvents = tomorrowEvents.is<JsonArray>() && tomorrowEvents.size() > 0;

  epd.setTextColor(GxEPD_BLACK);
  epd.setFont(&FreeSansBold9pt7b);
  printTruncatedText(8, todayTitleOffset, todayLabel.c_str(), 320, GxEPD_BLACK);

  if (todayEvents.is<JsonArray>()) {
    int i = 0;
    for (JsonVariant event : todayEvents.as<JsonArray>()) {
      drawItem(event, i, todayTitleOffset + 25);
      i++;
    }
  }

  if (hasTomorrowEvents) {
    epd.setFont(&FreeSansBold9pt7b);
    printTruncatedText(8, tomorrowTitleOffset, tomorrowLabel.c_str(), 320, GxEPD_BLACK);
    if (tomorrowEvents.is<JsonArray>()) {
      int i = 0;
      for (JsonVariant event : tomorrowEvents.as<JsonArray>()) {
        drawItem(event, i, tomorrowTitleOffset + 25);
        i++;
      }
    }
  }
}

void drawItem(const JsonVariant& event, int index, int initialItemOffset) {
  int16_t xb, yb;
  uint16_t wb, hb;
  int16_t yOffset = initialItemOffset + (lineHeight * index);
  String summary = event["summary"].as<String>();
  String startTime = event["start"].as<String>();
  String status = event["status"].as<String>();

  // Draw appointment
  epd.setFont(&FreeSansBold9pt7b);
  epd.drawRect(0, yOffset - 18, W, lineHeight + 1, GxEPD_BLACK);
  printTruncatedText(xOffset, yOffset, summary.c_str(), 290, GxEPD_BLACK);

  // Draw start time
  epd.setFont(&FreeMonoBold9pt7b);
  epd.setCursor(W - 70, yOffset);
  epd.getTextBounds(startTime, W - 70, lineHeight, &xb, &yb, &wb, &hb);
  epd.print(startTime);

  if (status.equals("accepted")) {
    epd.fillCircle(W - 80, yOffset - 4, 4, GxEPD_BLACK);
  }
  if (status.equals("declined")) {
    epd.setCursor(W - 84, yOffset);
    epd.getTextBounds("X", W - 80, yOffset, &xb, &yb, &wb, &hb);
    epd.print("X");
  }
  if (status.equals("needsAction")) {
    epd.drawCircle(W - 80, yOffset - 4, 4, GxEPD_BLACK);
  }
  if (status.equals("tentative")) {
    epd.drawCircle(W - 80, yOffset - 4, 4, GxEPD_BLACK);
    epd.fillCircle(W - 80, yOffset - 4, 1, GxEPD_BLACK);
  }
}

void updateScreen(const void* pv) {
  epd.setFullWindow();
  if (todayEvents.is<JsonArray>() && todayEvents.size() == 0) {
    drawIdle();
  } else if (activeEvent.is<JsonObject>()) {
    drawActiveMeeting();
  } else {
    drawItems();
  }
}

void epdPower(int state) {
  pinMode(PWR, OUTPUT);
  digitalWrite(PWR, state);
}

void drawLoading(const void* pv) {
  epd.setRotation(0);
  drawIdle();
  epd.fillRect(0, 100, W, 100, GxEPD_BLACK);
  epd.setTextSize(1);
  epd.setTextColor(GxEPD_WHITE);
  epd.setFont(&FreeMonoBold9pt7b);
  epd.setFullWindow();
  epd.setCursor(160, 150);
  epd.print("Loading!");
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

    todayEvents = doc["today"]["events"];
    tomorrowEvents = doc["tomorrow"]["events"];
    activeEvent = doc["activeEvent"];

    String today = doc["today"]["label"].as<String>();
    String tomorrow = doc["tomorrow"]["label"].as<String>();
    bool isOffpeak = doc["isOffpeak"].as<bool>();
    // The backend says how long to sleep so off-peak naps end at the next meeting, 08:00 or midnight
    uint32_t sleepSeconds = doc["sleepSeconds"] | (isOffpeak ? MAX_SLEEP_S : RETRY_SLEEP_S);

    todayLabel = today;
    tomorrowLabel = tomorrow;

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

void printTruncatedText(int x, int y, const char* text, int maxWidth, uint16_t color) {
  epd.setTextSize(1);
  epd.setTextColor(color);

  int16_t x1, y1;
  uint16_t w, h;
  epd.getTextBounds(text, x, y, &x1, &y1, &w, &h);

  if (w <= maxWidth) {
    epd.setCursor(x, y);
    epd.print(text);
  } else {
    char buffer[256];
    size_t ellipsisLen = 3;  // For "..."
    int ellipsisWidth = 0;
    epd.getTextBounds("...", 0, 0, &x1, &y1, (uint16_t*)&ellipsisWidth, &h);

    size_t currentLen = 0;
    // Iterate through the string character by character to find the truncation point
    for (size_t i = 0; i < strlen(text); ++i) {
      buffer[i] = text[i];
      buffer[i + 1] = '\0';  // Null-terminate for getTextBounds
      epd.getTextBounds(buffer, x, y, &x1, &y1, &w, &h);
      if (w > (maxWidth - ellipsisWidth)) {
        // If adding this character makes it too long, use the previous length
        currentLen = i;
        if (currentLen > 0) {
          buffer[currentLen] = '\0';  // Truncate and add ellipsis
        } else {
          buffer[0] = '\0';  // If even the first char is too long, just use ellipsis
        }
        break;
      }
      currentLen = i + 1;  // Update current length if character fits
    }

    // Ensure there's space for "..."
    if (currentLen + ellipsisLen >= sizeof(buffer)) {
      // Not enough space for ellipsis, just print what fits
      epd.setCursor(x, y);
      epd.print(buffer);
      return;
    }

    strncat(buffer, "...", sizeof(buffer) - strlen(buffer) - 1);
    epd.setCursor(x, y);
    epd.print(buffer);
  }
}

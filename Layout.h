// Everything drawn on the e-paper display.
//
// Shared by the sketch (drawing on the real panel) and by tools/screenshot
// (drawing into a PNG on your computer), so a screenshot shows exactly what the
// panel will show. Change the layout here, then run tools/screenshot/screenshot.sh
// to see the result without flashing the board.
//
// The functions are templates over the display type: anything with the
// Adafruit_GFX drawing API plus GxEPD2's drawInvertedBitmap().
#pragma once

#include <ArduinoJson.h>
#include <Fonts/FreeSansBold9pt7b.h>
#include <Fonts/FreeMonoBold9pt7b.h>
#include <Fonts/FreeSerifBoldItalic12pt7b.h>
#include <stdio.h>
#include <string.h>
#include "images.h"

#ifndef GxEPD_BLACK
#define GxEPD_BLACK 0x0000
#define GxEPD_WHITE 0xFFFF
#endif

namespace layout {

const int W = 400;
const int H = 300;
const int xOffset = 16;
const int lineHeight = 28;

// Prints text at (x, y), cut short with "..." if it is wider than maxWidth pixels
template <typename Display>
void printTruncatedText(Display& d, int x, int y, const char* text, int maxWidth, uint16_t color) {
  d.setTextSize(1);
  d.setTextColor(color);

  int16_t x1, y1;
  uint16_t w, h;
  d.getTextBounds(text, x, y, &x1, &y1, &w, &h);

  if (w <= maxWidth) {
    d.setCursor(x, y);
    d.print(text);
    return;
  }

  char buffer[256];
  uint16_t ellipsisWidth = 0;
  d.getTextBounds("...", 0, 0, &x1, &y1, &ellipsisWidth, &h);

  // Add characters until the next one would no longer leave room for "..."
  size_t len = 0;
  size_t textLen = strlen(text);
  buffer[0] = '\0';
  while (len < textLen && len < sizeof(buffer) - 4) {
    buffer[len] = text[len];
    buffer[len + 1] = '\0';
    d.getTextBounds(buffer, x, y, &x1, &y1, &w, &h);
    if (w > maxWidth - ellipsisWidth) {
      buffer[len] = '\0';
      break;
    }
    len++;
  }

  strcat(buffer, "...");
  d.setCursor(x, y);
  d.print(buffer);
}

// One row: a box with the event title, start time and response status
template <typename Display>
void drawItem(Display& d, JsonVariantConst event, int index, int initialItemOffset) {
  int16_t yOffset = initialItemOffset + (lineHeight * index);
  const char* summary = event["summary"] | "";
  const char* startTime = event["start"] | "";
  const char* status = event["status"] | "";

  // Appointment
  d.setFont(&FreeSansBold9pt7b);
  d.drawRect(0, yOffset - 18, W, lineHeight + 1, GxEPD_BLACK);
  printTruncatedText(d, xOffset, yOffset, summary, 290, GxEPD_BLACK);

  // Start time
  d.setFont(&FreeMonoBold9pt7b);
  d.setCursor(W - 70, yOffset);
  d.print(startTime);

  // Status marker
  if (strcmp(status, "accepted") == 0) {
    d.fillCircle(W - 80, yOffset - 4, 4, GxEPD_BLACK);
  }
  if (strcmp(status, "declined") == 0) {
    d.setCursor(W - 84, yOffset);
    d.print("X");
  }
  if (strcmp(status, "needsAction") == 0) {
    d.drawCircle(W - 80, yOffset - 4, 4, GxEPD_BLACK);
  }
  if (strcmp(status, "tentative") == 0) {
    d.drawCircle(W - 80, yOffset - 4, 4, GxEPD_BLACK);
    d.fillCircle(W - 80, yOffset - 4, 1, GxEPD_BLACK);
  }
}

// Today's events, then tomorrow's (if there are any)
template <typename Display>
void drawItems(Display& d, JsonVariantConst today, JsonVariantConst tomorrow) {
  JsonArrayConst todayEvents = today["events"];
  JsonArrayConst tomorrowEvents = tomorrow["events"];
  int todayTitleOffset = 32;
  int tomorrowTitleOffset = todayTitleOffset + (lineHeight * todayEvents.size()) + 32;

  d.setTextColor(GxEPD_BLACK);
  d.setFont(&FreeSansBold9pt7b);
  printTruncatedText(d, 8, todayTitleOffset, today["label"] | "", 320, GxEPD_BLACK);

  int i = 0;
  for (JsonVariantConst event : todayEvents) {
    drawItem(d, event, i++, todayTitleOffset + 25);
  }

  if (tomorrowEvents.size() > 0) {
    d.setFont(&FreeSansBold9pt7b);
    printTruncatedText(d, 8, tomorrowTitleOffset, tomorrow["label"] | "", 320, GxEPD_BLACK);
    i = 0;
    for (JsonVariantConst event : tomorrowEvents) {
      drawItem(d, event, i++, tomorrowTitleOffset + 25);
    }
  }
}

// The meeting in progress: a black banner with title and time over a meeting picture
template <typename Display>
void drawActiveMeeting(Display& d, JsonVariantConst activeEvent, int imageIndex) {
  char timeRange[32];
  snprintf(timeRange, sizeof(timeRange), "%s - %s", activeEvent["start"] | "", activeEvent["end"] | "");

  d.fillRect(0, 0, W, 80, GxEPD_BLACK);
  d.setFont(&FreeSerifBoldItalic12pt7b);
  printTruncatedText(d, 16, 40, activeEvent["summary"] | "", 320, GxEPD_WHITE);
  d.setFont(&FreeMonoBold9pt7b);
  printTruncatedText(d, 16, 68, timeRange, 320, GxEPD_WHITE);

  d.drawInvertedBitmap(0, 80, epd_bitmap_meetingArray[imageIndex % epd_bitmap_meetingArray_LEN], 400, 195, GxEPD_BLACK);
}

// Nothing left today: a full-screen picture
template <typename Display>
void drawIdle(Display& d, int imageIndex) {
  d.drawInvertedBitmap(0, 0, epd_bitmap_allArray[imageIndex % epd_bitmap_allArray_LEN], 400, 300, GxEPD_BLACK);
  d.drawFastHLine(0, H - 1, W, GxEPD_WHITE);
}

// A fingerprint of what drawCalendar() would show, so the board only redraws when the
// screen would actually look different. (The backend's own hash also changes for things
// the screen doesn't show.) Keep it in step with drawCalendar() below.
inline uint32_t fingerprint(JsonVariantConst calendar) {
  uint32_t h = 2166136261u;  // FNV-1a
  auto add = [&h](const char* s) {
    for (; s && *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
    h = (h ^ 0x1F) * 16777619u;  // field separator
  };
  auto addEvents = [&](JsonVariantConst day) {
    add(day["label"] | "");
    for (JsonVariantConst event : day["events"].as<JsonArrayConst>()) {
      add(event["summary"] | "");
      add(event["start"] | "");
      add(event["status"] | "");
    }
  };

  JsonVariantConst todayEvents = calendar["today"]["events"];
  JsonVariantConst activeEvent = calendar["activeEvent"];
  if (todayEvents.is<JsonArrayConst>() && todayEvents.size() == 0) {
    add("idle");
  } else if (activeEvent.is<JsonObjectConst>()) {
    add("active");
    add(activeEvent["summary"] | "");
    add(activeEvent["start"] | "");
    add(activeEvent["end"] | "");
  } else {
    add("list");
    addEvents(calendar["today"]);
    if (calendar["tomorrow"]["events"].size() > 0) addEvents(calendar["tomorrow"]);
  }
  return h;
}

// Draws the whole screen for a calendar response (see the README for its format).
// The image indexes pick which picture the idle and meeting screens use.
template <typename Display>
void drawCalendar(Display& d, JsonVariantConst calendar, int idleImage, int meetingImage) {
  JsonVariantConst todayEvents = calendar["today"]["events"];
  JsonVariantConst activeEvent = calendar["activeEvent"];

  if (todayEvents.is<JsonArrayConst>() && todayEvents.size() == 0) {
    drawIdle(d, idleImage);
  } else if (activeEvent.is<JsonObjectConst>()) {
    drawActiveMeeting(d, activeEvent, meetingImage);
  } else {
    drawItems(d, calendar["today"], calendar["tomorrow"]);
  }
}

}  // namespace layout

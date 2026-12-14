// When to wake up next. Plain C++ with no hardware calls, so it can be tested on a computer.
//
// The Apps Script backend suggests a sleep time (sleepSeconds), but only off-peak and
// capped at 30 minutes. With the local time (set from the HTTP Date header), the board
// can do better on its own:
//   - peak hours: wake for the next meeting start or end, and at least every PEAK_MAX_SLEEP_S
//     to pick up calendar changes, instead of every minute
//   - night: sleep through until NIGHT_END_HOUR, unless a meeting starts or ends earlier
//   - other off-peak time: follow the backend's suggestion
#pragma once

#include <ArduinoJson.h>
#include <stdio.h>
#include <time.h>

namespace schedule {

struct Config {
  long peakMaxSleep;   // longest nap during peak hours, in seconds
  int nightStartHour;  // night runs from this hour...
  int nightEndHour;    // ...until this hour the next morning
  long minSleep;       // never sleep less than this
  long maxSleep;       // never sleep more than this
};

const long DAY = 24L * 60 * 60;
const long SLACK = 5;  // wake a few seconds after a boundary, not just before it

// "09:30" -> seconds since midnight, or -1
inline long parseTime(const char* hhmm) {
  if (!hhmm) return -1;
  int h, m;
  if (sscanf(hhmm, "%d:%d", &h, &m) != 2 || h < 0 || h > 23 || m < 0 || m > 59) return -1;
  return h * 3600L + m * 60L;
}

// Seconds from now until the next start or end of a listed event, or -1 if there is none.
// Today's events count from today's midnight, tomorrow's from tomorrow's.
inline long secondsToNextBoundary(JsonVariantConst calendar, long nowOfDay) {
  long best = -1;
  const char* days[] = {"today", "tomorrow"};
  for (int day = 0; day < 2; day++) {
    for (JsonVariantConst event : calendar[days[day]]["events"].as<JsonArrayConst>()) {
      const char* fields[] = {"start", "end"};
      for (const char* field : fields) {
        long t = parseTime(event[field] | (const char*)nullptr);
        if (t < 0) continue;
        long delta = day * DAY + t - nowOfDay;
        if (delta > 0 && (best < 0 || delta < best)) best = delta;
      }
    }
  }
  return best;
}

inline bool isNight(int hour, const Config& config) {
  if (config.nightStartHour > config.nightEndHour) {
    return hour >= config.nightStartHour || hour < config.nightEndHour;
  }
  return hour >= config.nightStartHour && hour < config.nightEndHour;
}

// How long to sleep, given the calendar response and the local time
inline long sleepSeconds(JsonVariantConst calendar, const struct tm& local, const Config& config) {
  long nowOfDay = local.tm_hour * 3600L + local.tm_min * 60L + local.tm_sec;
  bool offpeak = calendar["isOffpeak"] | false;
  long seconds;

  if (!offpeak) {
    seconds = config.peakMaxSleep;
  } else if (isNight(local.tm_hour, config)) {
    long untilMorning = config.nightEndHour * 3600L - nowOfDay;
    if (untilMorning <= 0) untilMorning += DAY;
    seconds = untilMorning + SLACK;
  } else {
    seconds = calendar["sleepSeconds"] | 1800L;
  }

  long boundary = secondsToNextBoundary(calendar, nowOfDay);
  if (boundary >= 0 && boundary + SLACK < seconds) seconds = boundary + SLACK;

  if (seconds < config.minSleep) seconds = config.minSleep;
  if (seconds > config.maxSleep) seconds = config.maxSleep;
  return seconds;
}

}  // namespace schedule

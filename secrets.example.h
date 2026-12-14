// Copy this file to secrets.h and fill in your own values.
// secrets.h is ignored by git so your credentials stay local.
#pragma once

#define WIFI_SSID "your-wifi-name"
#define WIFI_PASSWORD "your-wifi-password"

// Deployed Google Apps Script web app URL that returns the calendar JSON
#define CALENDAR_URL "https://script.google.com/macros/s/YOUR_DEPLOYMENT_ID/exec"

// Optional: your time zone as a POSIX TZ string, matching the Apps Script project's time zone.
// Defaults to Europe/Amsterdam. Find yours at https://github.com/nayarsystems/posix_tz_db/blob/master/zones.csv
// #define TIMEZONE "CET-1CEST,M3.5.0,M10.5.0/3"

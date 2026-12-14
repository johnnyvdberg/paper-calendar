# E-paper Calendar

An ESP32-S3 sketch that shows your upcoming meetings on a 4.2" (400×300) black-and-white e-paper display.

- Lists today's and tomorrow's events, with your response status (● accepted, ○ needs action, X declined).
- When a meeting is in progress, shows its title and time range over an illustration.
- With no events today, shows a random idle illustration.
- Only redraws when the calendar changes (via a hash), and deep-sleeps between checks: 1 minute normally, 30 minutes off-peak.
- A watchdog restarts the board if it hangs, and stops retrying after 10 consecutive crashes.

## Hardware

- ESP32-S3 board
- 4.2" e-paper panel driven by `GxEPD2_420_GYE042A87`

| Signal | GPIO |
|--------|------|
| PWR    | 7    |
| BUSY   | 48   |
| RES    | 47   |
| DC     | 46   |
| CS     | 45   |

## Libraries

Install through the Arduino Library Manager:

- [GxEPD2](https://github.com/ZinggJM/GxEPD2) (pulls in Adafruit GFX)
- [ArduinoJson](https://arduinojson.org/) (v7)

## Setup

1. Copy `secrets.example.h` to `secrets.h` and fill in your Wi-Fi details and calendar URL.
2. Open `Calendar.ino` in the Arduino IDE, select your ESP32-S3 board, and upload.

`secrets.h` is ignored by git, so your credentials stay out of the repository.

## Calendar endpoint

The sketch fetches JSON from `CALENDAR_URL` (for example, a Google Apps Script web app that reads your calendar). It expects:

```json
{
  "hash": "md5-of-the-payload",
  "isOffpeak": false,
  "activeEvent": { "summary": "Standup", "start": "09:00", "end": "09:15" },
  "today":    { "label": "Today", "events": [
    { "summary": "Standup", "start": "09:00", "status": "accepted" }
  ]},
  "tomorrow": { "label": "Tomorrow", "events": [] }
}
```

- `activeEvent` is `null` when no meeting is in progress.
- `status` is one of `accepted`, `declined` or `needsAction`.
- `hash` is at most 32 characters.

## Images

`images.h` holds the 1-bit bitmaps (400×300 idle screens, 400×195 meeting screens) as PROGMEM arrays, for example generated with [image2cpp](https://javl.github.io/image2cpp/).

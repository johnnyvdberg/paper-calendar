# E-paper Calendar

An ESP32-S3 sketch that shows your upcoming meetings on a 4.2" (400×300) black-and-white e-paper display ([Elecrow CrowPanel](HARDWARE.md)).

- Lists today's and tomorrow's events, with your response status (● accepted, ◉ tentative, ○ needs action, X declined).
- When a meeting is in progress, shows its title and time range over an illustration.
- With no events today, shows a random idle illustration.
- Press Menu, Exit or the rotary switch to refresh straight away (and get a new picture).
- A watchdog restarts the board if it hangs. After 10 crashes in a row it backs off for an hour.

## Power use

The board spends almost all its time in deep sleep. What uses power is waking up, so the sketch wakes rarely and briefly:

- **Wakes only when needed:** during working hours it wakes for each meeting start and end, and otherwise every 5 minutes to pick up calendar changes. At night (22:00–07:00) it sleeps through until morning or the next meeting. Other off-peak time follows the backend's suggestion (at most 30 minutes). The clock comes from the `Date` header of the calendar response, so no time server is needed.
- **Short wakes:** reconnects to Wi-Fi with the channel, access point and IP address from the previous wake (DHCP runs again every 6 hours, or if that fails), runs the CPU at 80 MHz, and transmits at lower power when the signal is strong.
- **Redraws only on visible changes:** it compares a fingerprint of what would be drawn with what's on screen, and only refreshes the panel if they differ. The panel is powered off between redraws.
- **Fails cheaply:** if Wi-Fi isn't available it gives up after 10 seconds and tries again in 5 minutes. If the calendar can't be fetched it keeps the current screen and retries a minute later.

Each wake logs its timings on the serial port (115200 baud), ending with `Awake for … ms`, so you can measure the effect of changes. The settings (times, intervals, time zone) are at the top of [`Calendar.ino`](Calendar.ino).

## Hardware

An [Elecrow CrowPanel ESP32 4.2" E-Paper HMI Display](HARDWARE.md): an ESP32-S3 (8 MB flash, 8 MB PSRAM) with a 400×300 SSD1683 e-paper panel, driven by GxEPD2's `GxEPD2_420_GYE042A87`. See [HARDWARE.md](HARDWARE.md) for specifications, pins, board settings and Elecrow's datasheets and schematic.

## Libraries

Install through the Arduino Library Manager:

- [GxEPD2](https://github.com/ZinggJM/GxEPD2) (pulls in Adafruit GFX)
- [ArduinoJson](https://arduinojson.org/) (v7)

## Setup

1. Deploy the Apps Script backend (below) and copy its web app URL.
2. Copy `secrets.example.h` to `secrets.h` and fill in your Wi-Fi details and the web app URL. If you're not in the Central European time zone, also set `TIMEZONE` there (see the example file). It must match the Apps Script project's time zone.
3. Plug in the board and flash it:

   ```bash
   tools/flash.sh
   ```

   Or open `Calendar.ino` in the Arduino IDE and upload from there. Either way, the board settings come from `sketch.yaml`, which selects the ESP32-S3 with the **Huge APP** partition scheme. The images make the sketch about 1.3 MB, which doesn't fit the default partition.

`secrets.h` is ignored by git, so your credentials stay out of the repository.

## Flashing from the command line

[`tools/flash.sh`](tools/flash.sh) compiles and uploads without opening the IDE. It uses `arduino-cli`: the one on your `PATH`, `$ARDUINO_CLI`, or the copy inside the Arduino IDE app.

| Command | What it does |
|---|---|
| `tools/flash.sh` | Compile and upload. Finds the board's USB serial port on its own. |
| `tools/flash.sh --port /dev/cu.usbserial-1140` | Upload to a specific port, when more than one is plugged in. |
| `tools/flash.sh --monitor` | Upload, then show the board's serial output (Ctrl-C to quit). |
| `tools/flash.sh --compile-only` | Just check that it builds. |

## Calendar backend (Google Apps Script)

[`apps-script/Code.gs`](apps-script/Code.gs) is a small web app that reads your Google Calendar and returns the JSON the display needs. It runs under your own Google account, so the ESP32 never has to handle Google sign-in.

### Deploy it

1. Go to [script.google.com](https://script.google.com) and click **New project**.
2. Replace the contents of `Code.gs` with [`apps-script/Code.gs`](apps-script/Code.gs).
3. Turn on the Calendar API: in the left sidebar, click **+** next to **Services**, choose **Google Calendar API**, and click **Add**. Keep the identifier `Calendar`.
4. Set your time zone: open **Project Settings** (gear icon) and pick your time zone. Day labels, event times and off-peak hours all use it.
5. Click **Deploy → New deployment**, choose the type **Web app**, and set:
   - **Execute as:** Me
   - **Who has access:** Anyone
6. Click **Deploy**, grant access to your calendar when asked, and copy the **Web app URL** (it ends in `/exec`). Put it in `secrets.h` as `CALENDAR_URL`.

Open the URL in a browser to check it: you should see JSON like the example below.

> **Keep the URL private.** With access set to *Anyone*, whoever has the URL can read your upcoming events. If it leaks, archive that deployment and create a new one.

### Updating it

After editing the script, use **Deploy → Manage deployments**, edit your deployment, and pick **New version**. This keeps the same URL. Creating a *new* deployment gives you a new URL that you would need to put in `secrets.h` again.

### Configuration

All in `Code.gs`:

| Setting | Where | Default |
|---|---|---|
| Calendar | `calendarId` | `'primary'` (your main calendar). Use a calendar's ID from its settings page to show another. |
| Events fetched | `maxResults` | `8` upcoming events, across today and tomorrow |
| Off-peak hours | `isOffpeak` | Before 08:00, from 18:00, and weekends. The display checks every minute during peak hours. Off-peak it sleeps up to 30 minutes, but wakes for the next meeting start or end, 08:00 on a weekday, and midnight. If you change the hours, also change `PEAK_START_HOUR` in `getSleepSeconds`. |
| Day label format | `formatLocalDate` | `EEEE d MMMM`, e.g. *Monday 14 December* |

All-day events are left out of the lists. A meeting that started yesterday and is still running (past midnight) is listed under today.

### Response format

```json
{
  "hash": "32-character MD5 of the rest of the response",
  "isOffpeak": false,
  "activeEvent": { "summary": "Standup", "start": "09:00", "end": "09:15", "status": "accepted", "isActive": true },
  "dayEvent": { "summary": "Conference", "status": "accepted" },
  "today":    { "label": "Monday 14 December", "events": [
    { "summary": "Standup", "start": "09:00", "end": "09:15", "status": "accepted", "isActive": true }
  ]},
  "tomorrow": { "label": "Tuesday 15 December", "events": [] },
  "sleepSeconds": 60
}
```

- `activeEvent` is left out when no meeting is in progress.
- `status` is one of `accepted`, `declined`, `tentative` or `needsAction`. The display marks all four.
- `dayEvent` is the first upcoming all-day event. The display doesn't use it yet.
- The display only redraws when `hash` changes.
- `sleepSeconds` (60–1800) is how long the display sleeps before the next check. It isn't part of the hash.
- On failure the script returns `{"status": "error", "message": "..."}`. The display then leaves the screen as it is and retries after a minute.

## Screenshots

You can preview the display on your computer, without flashing the board. Everything drawn on screen lives in [`Layout.h`](Layout.h), and the board uses it too, so the preview matches the panel pixel for pixel. Change the layout, run the tool, and look at the PNGs.

```bash
tools/screenshot/screenshot.sh
```

This renders every sample in [`tools/screenshot/samples`](tools/screenshot/samples) (a busy day, a full day, a meeting in progress, an empty day) to `screenshots/` at 2× size. The first run builds the tool, and it rebuilds itself whenever `Layout.h`, `images.h` or the tool changes.

Other ways to run it:

```bash
tools/screenshot/screenshot.sh my-day.json --scale 3
```

```bash
tools/screenshot/screenshot.sh --live
```

- Pass any calendar response (see *Response format*) to render that instead. Copy a sample to try layouts with long titles, many events and so on.
- `--live` downloads your real calendar from `CALENDAR_URL` in `secrets.h` and renders it to `screenshots/live.png`.
- `--idle N` and `--meeting N` pick which picture the idle and meeting screens use (the board picks one at random).
- `--scale N` enlarges the image.

It needs a C++ compiler (on macOS: `xcode-select --install`) and the Adafruit GFX and ArduinoJson libraries from the Arduino IDE. If they aren't in `~/Documents/Arduino/libraries`, set `ARDUINO_LIBRARIES` to their folder.

## Pictures

The idle and meeting screens show a random picture from [`pictures/`](pictures):

- `pictures/idle/` — 400×300, full screen when no meetings are left today
- `pictures/meeting/` — 400×195, below the banner during a meeting

They're 1-bit PNGs. `images.h`, which the sketch compiles in, is generated from them, so don't edit it by hand.

To add, preview and manage pictures, run:

```bash
tools/pictures/pictures.sh
```

This opens a picture manager in your browser:

- **Add:** drop in an image file, drag one in from another browser tab, paste one (⌘V) or give a link. Crop it with the box (locked to the category's shape) and adjust brightness, contrast and sharpness. The preview shows the exact pixels the display gets, inside a frame marking the screen's edges, with the meeting banner where it applies.
- **Dithering:** all ten algorithms are shown side by side; click the one that looks best. Atkinson is the default, being the most common recommendation for black-and-white e-ink (crisp, high contrast). Floyd–Steinberg keeps photo tones more faithful, and Threshold suits line art. An optional *Direct Binary Search* pass refines the result for the panel's pixel density and viewing distance.
- **Manage:** click a picture to preview it on the display, rename or delete it, or move it to the other category. Moving crops or pads it to the new height, and you choose which part to keep.
- **Capacity:** the bar at the top shows how much of the flash the pictures use. Each idle picture is 15 KB and each meeting picture about 10 KB. There's room for about 130 idle pictures.

Every change rewrites `images.h` straight away. Flash the board (`tools/flash.sh`) to put the new set on the display. If you add or edit PNGs in `pictures/` some other way, regenerate the header with `tools/pictures/pictures.sh build`.

The tool uses [Pillow](https://python-pillow.org) for the image work, [epaper-dithering](https://pypi.org/project/epaper-dithering/) for dithering, and [Cropper.js](https://github.com/fengyuan-chen/cropperjs) (loaded from a CDN) for cropping. The Python libraries are installed into `tools/pictures/.venv` on the first run, and again whenever `requirements.txt` changes.

# Hardware

This project runs on the **Elecrow CrowPanel ESP32 4.2" E-Paper HMI Display** (SKU **DIE07300S**): an ESP32-S3 board with a built-in 400×300 black-and-white e-paper panel, buttons and a white acrylic case.

Product page: <https://www.elecrow.com/crowpanel-esp32-4-2-e-paper-hmi-display-with-400-300-resolution-black-white-color-driven-by-spi-interface.html>

## Specifications

From Elecrow's product page.

### Controller

| | |
|---|---|
| Module | ESP32-S3-WROOM-1-N8R8 |
| CPU | Up to 240 MHz |
| Flash | 8 MB |
| PSRAM | 8 MB |
| Wireless | Wi-Fi (the page doesn't give versions; the ESP32-S3 has 2.4 GHz Wi-Fi and Bluetooth LE) |

### Display

| | |
|---|---|
| Size | 4.2" |
| Resolution | 400 × 300 |
| Colors | Black and white |
| Type | Active matrix electrophoretic (AM EPD), anti-glare surface |
| Active area | 84.8 × 63.6 mm |
| Pixel pitch | 0.212 × 0.212 mm |
| Driver IC | SSD1683 |
| Interface | 3- or 4-wire SPI |
| Refresh | Full and partial |
| Viewing angle | Full |

### Inputs and connectors

| | |
|---|---|
| Buttons | Rotary switch, Menu, Back, Reset, BOOT |
| Connectors | UART0, GPIO header (the description mentions 2 × 10 pins), battery (SH1.0 2-pin, 2.2–3.7 V), TF (microSD) card slot |
| USB | For power and programming (included cable) |

### Environment and physical

| | |
|---|---|
| Operating temperature | 0–50 °C |
| Storage temperature | −25–70 °C |
| Weight | 185 g |
| In the box | Display unit, USB cable |

## How this project uses it

### Pins

As used in [`Calendar.ino`](Calendar.ino):

| Function | GPIO |
|---|---|
| E-paper power enable (`PWR`) | 7 |
| E-paper BUSY | 48 |
| E-paper RESET | 47 |
| E-paper DC | 46 |
| E-paper CS | 45 |
| Menu button (`MENU_KEY`) | 2 |
| Exit button (`EXIT_KEY`) | 1 |
| Rotary switch up (`ROTARY_UP`) | 6 |
| Rotary switch down (`ROTARY_DOWN`) | 4 |
| Rotary switch press (`ROTARY_PRESS`) | 5 |

Button pins are from Elecrow's wiki. On this board the buttons read HIGH when idle, so a press pulls them LOW. Menu, Exit and the rotary press wake the board from deep sleep (ext1 wake-up, any low). Before sleeping the sketch checks each one reads HIGH, so a stuck button can't keep waking it. SPI clock and data use the ESP32-S3's default SPI pins. Check the schematic below before reusing other GPIOs.

### Driver and board settings

- **E-paper driver:** GxEPD2's `GxEPD2_420_GYE042A87`, a 4.2" SSD1683 panel driver, fits this display.
- **Board in Arduino:** generic **ESP32S3 Dev Module** (`esp32:esp32:esp32s3`) with the **Huge APP** partition scheme, set in [`sketch.yaml`](sketch.yaml). Huge APP uses only 4 MB of the 8 MB flash, which is plenty here.
- **Upload speed:** 460800 baud. The board's USB-to-serial chip loses the connection at the default 921600.
- **What esptool reports:** an ESP32-S3 (QFN56) rev 0.2 with Wi-Fi, BLE and 8 MB embedded PSRAM, on a 40 MHz crystal.
- **E-paper power:** the panel is powered through GPIO 7. The sketch switches it on only while drawing and off before deep sleep.
- **E-paper init:** `epd.init(115200, false, ...)`. With `initial = true`, GxEPD2 adds a clear-to-white full refresh before every image, which doubled the refresh time and energy.

## Documentation

Elecrow's downloads for this board:

- [Wiki and demo code](https://www.elecrow.com/wiki/CrowPanel_ESP32_E-paper_4.2-inch_HMI_Display.html)
- [Schematic (PDF)](https://www.elecrow.com/download/product/DIE07300S/CrowPanel_ESP32_Display-4.2(E)_Inch.pdf)
- [User manual (PDF)](https://www.elecrow.com/download/product/DIE07300S/User_Manual_for_ESP32_E-Paper_HMI_Display.pdf)
- [SSD1683 datasheet](https://www.elecrow.com/download/product/DIE07300S/SSD1683_Datasheet.PDF)
- [Panel spec, SE0420NQN42-MNG-A0](https://www.elecrow.com/download/product/DIE07300S/SE0420NQN42-MNG-A0_SPEC.pdf)
- [ESP32-S3-WROOM-1 datasheet](https://www.elecrow.com/download/product/DIE07300S/esp32-s3-wroom-1_datasheet.pdf)
- [3D model (zip)](https://www.elecrow.com/download/product/DIE07300S/3D_File_CrowPanel_ESP32_4.2%E2%80%9D_E-paper_HMI_Display.zip)
- [Elecrow forum, display section](https://forum.elecrow.com/categories/display)

// Renders the display layout (Layout.h) to a PNG on your computer.
//
//   screenshot <calendar.json> <output.png> [--idle N] [--meeting N] [--scale N]
//
// calendar.json is a response from the Apps Script backend (see the README).
// --idle / --meeting pick which picture the idle and meeting screens use
// (the board picks one at random). --scale enlarges the image, e.g. --scale 2.
//
// Build and run it through screenshot.sh, which sets up the include paths.

#include <Adafruit_GFX.h>
#include <ArduinoJson.h>

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "Layout.h"

// A 1-bit canvas with the one GxEPD2 call the layout uses that Adafruit GFX lacks.
// Bit set = white, as on the panel.
class EpdCanvas : public GFXcanvas1 {
public:
  EpdCanvas(int16_t w, int16_t h) : GFXcanvas1(w, h) {}

  // Same as GxEPD2: draws `color` wherever the bitmap bit is 0
  void drawInvertedBitmap(int16_t x, int16_t y, const uint8_t bitmap[], int16_t w, int16_t h, uint16_t color) {
    int16_t byteWidth = (w + 7) / 8;
    uint8_t byte = 0;
    for (int16_t j = 0; j < h; j++) {
      for (int16_t i = 0; i < w; i++) {
        if (i & 7) byte <<= 1;
        else byte = bitmap[j * byteWidth + i / 8];
        if (!(byte & 0x80)) drawPixel(x + i, y + j, color);
      }
    }
  }
};

// --- Minimal PNG writer (8-bit grayscale, uncompressed deflate) ---

static uint32_t crc32(const uint8_t *data, size_t len, uint32_t crc = 0) {
  static uint32_t table[256];
  if (!table[1]) {
    for (uint32_t n = 0; n < 256; n++) {
      uint32_t c = n;
      for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
      table[n] = c;
    }
  }
  crc = ~crc;
  for (size_t i = 0; i < len; i++) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
  return ~crc;
}

static void put32(std::vector<uint8_t> &out, uint32_t v) {
  for (int s = 24; s >= 0; s -= 8) out.push_back((v >> s) & 0xFF);
}

static void chunk(std::vector<uint8_t> &png, const char *type, const std::vector<uint8_t> &data) {
  put32(png, data.size());
  std::vector<uint8_t> body(type, type + 4);
  body.insert(body.end(), data.begin(), data.end());
  png.insert(png.end(), body.begin(), body.end());
  put32(png, crc32(body.data(), body.size()));
}

static bool writePng(const char *path, const std::vector<uint8_t> &gray, int w, int h) {
  std::vector<uint8_t> raw;  // each row starts with filter type 0
  for (int y = 0; y < h; y++) {
    raw.push_back(0);
    raw.insert(raw.end(), gray.begin() + y * w, gray.begin() + (y + 1) * w);
  }

  std::vector<uint8_t> z = {0x78, 0x01};  // zlib header, stored blocks follow
  for (size_t pos = 0; pos < raw.size() || pos == 0;) {
    size_t n = std::min<size_t>(65535, raw.size() - pos);
    bool last = pos + n >= raw.size();
    z.push_back(last ? 1 : 0);
    z.push_back(n & 0xFF);
    z.push_back(n >> 8);
    z.push_back(~n & 0xFF);
    z.push_back((~n >> 8) & 0xFF);
    z.insert(z.end(), raw.begin() + pos, raw.begin() + pos + n);
    pos += n;
    if (last) break;
  }
  uint32_t a = 1, b = 0;
  for (uint8_t c : raw) {
    a = (a + c) % 65521;
    b = (b + a) % 65521;
  }
  put32(z, (b << 16) | a);

  std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
  std::vector<uint8_t> ihdr;
  put32(ihdr, w);
  put32(ihdr, h);
  ihdr.insert(ihdr.end(), {8, 0, 0, 0, 0});  // 8-bit grayscale
  chunk(png, "IHDR", ihdr);
  chunk(png, "IDAT", z);
  chunk(png, "IEND", {});

  std::ofstream f(path, std::ios::binary);
  f.write((const char *)png.data(), png.size());
  return f.good();
}

int main(int argc, char **argv) {
  if (argc < 3) {
    fprintf(stderr, "usage: %s <calendar.json> <output.png> [--idle N] [--meeting N] [--scale N]\n", argv[0]);
    return 2;
  }
  int idleImage = 0, meetingImage = 0, scale = 1;
  for (int i = 3; i + 1 < argc; i += 2) {
    std::string opt = argv[i];
    int value = atoi(argv[i + 1]);
    if (opt == "--idle") idleImage = value;
    else if (opt == "--meeting") meetingImage = value;
    else if (opt == "--scale") scale = value < 1 ? 1 : value;
    else {
      fprintf(stderr, "unknown option %s\n", opt.c_str());
      return 2;
    }
  }

  std::ifstream in(argv[1]);
  if (!in) {
    fprintf(stderr, "can't read %s\n", argv[1]);
    return 1;
  }
  std::stringstream json;
  json << in.rdbuf();

  JsonDocument doc;
  DeserializationError error = deserializeJson(doc, json.str());
  if (error) {
    fprintf(stderr, "%s: invalid JSON (%s)\n", argv[1], error.c_str());
    return 1;
  }
  if (doc["status"] == "error") {
    // The board ignores error responses and keeps its current screen
    fprintf(stderr, "%s is an error response; the display would keep its current screen\n", argv[1]);
    return 1;
  }

  EpdCanvas canvas(layout::W, layout::H);
  canvas.fillScreen(GxEPD_WHITE);  // GxEPD2's drawPaged() starts from a white screen too
  layout::drawCalendar(canvas, doc.as<JsonVariantConst>(), idleImage, meetingImage);

  int w = layout::W * scale, h = layout::H * scale;
  std::vector<uint8_t> gray(w * h);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++) gray[y * w + x] = canvas.getPixel(x / scale, y / scale) ? 255 : 0;

  if (!writePng(argv[2], gray, w, h)) {
    fprintf(stderr, "can't write %s\n", argv[2]);
    return 1;
  }
  printf("%s\n", argv[2]);
  return 0;
}

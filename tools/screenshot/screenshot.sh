#!/usr/bin/env bash
# Renders the display to PNG files on your computer, using the same drawing
# code as the board (Layout.h). See "Screenshots" in the README.
#
#   tools/screenshot/screenshot.sh                       every sample in tools/screenshot/samples
#   tools/screenshot/screenshot.sh my-day.json [opts]    one calendar response
#   tools/screenshot/screenshot.sh --live [opts]         your real calendar, via CALENDAR_URL in secrets.h
#
# opts: --idle N, --meeting N (which picture to use), --scale N (enlarge)
# PNGs go to screenshots/ in the sketch folder.
#
# Needs a C++ compiler (Xcode command line tools on macOS) and the Arduino
# libraries Adafruit GFX and ArduinoJson. Set ARDUINO_LIBRARIES if they
# aren't in ~/Documents/Arduino/libraries.
set -euo pipefail

TOOL_DIR="$(cd "$(dirname "$0")" && pwd)"
SKETCH_DIR="$(cd "$TOOL_DIR/../.." && pwd)"
LIBS="${ARDUINO_LIBRARIES:-$HOME/Documents/Arduino/libraries}"
GFX="$LIBS/Adafruit_GFX_Library"
JSON="$LIBS/ArduinoJson/src"
BUILD="$TOOL_DIR/build"
BIN="$BUILD/screenshot"
OUT="$SKETCH_DIR/screenshots"

for dir in "$GFX" "$JSON"; do
  if [ ! -d "$dir" ]; then
    echo "Can't find $dir. Install Adafruit GFX and ArduinoJson, or set ARDUINO_LIBRARIES." >&2
    exit 1
  fi
done

# Rebuild when the layout, images or this tool changed
mkdir -p "$BUILD" "$OUT"
if [ ! -x "$BIN" ] || [ -n "$(find "$SKETCH_DIR/Layout.h" "$SKETCH_DIR/images.h" "$TOOL_DIR/screenshot.cpp" "$TOOL_DIR/shim" -newer "$BIN" 2>/dev/null)" ]; then
  echo "Building screenshot tool..."
  "${CXX:-c++}" -std=c++17 -O1 -w \
    -DARDUINO=100 \
    -DARDUINOJSON_ENABLE_ARDUINO_STRING=0 -DARDUINOJSON_ENABLE_ARDUINO_STREAM=0 \
    -DARDUINOJSON_ENABLE_ARDUINO_PRINT=0 -DARDUINOJSON_ENABLE_PROGMEM=0 \
    -I"$TOOL_DIR/shim" -I"$GFX" -I"$JSON" -I"$SKETCH_DIR" \
    "$TOOL_DIR/screenshot.cpp" "$GFX/Adafruit_GFX.cpp" \
    -o "$BIN"
fi

if [ $# -eq 0 ]; then
  for json in "$TOOL_DIR"/samples/*.json; do
    "$BIN" "$json" "$OUT/$(basename "${json%.json}").png" --scale 2
  done
  exit 0
fi

if [ "$1" = "--live" ]; then
  shift
  url=$(sed -n 's/^#define CALENDAR_URL "\(.*\)"/\1/p' "$SKETCH_DIR/secrets.h" 2>/dev/null || true)
  if [ -z "$url" ]; then
    echo "No CALENDAR_URL found in secrets.h" >&2
    exit 1
  fi
  curl -fsSL "$url" -o "$OUT/live.json"
  "$BIN" "$OUT/live.json" "$OUT/live.png" "$@"
  exit 0
fi

json="$1"
shift
"$BIN" "$json" "$OUT/$(basename "${json%.json}").png" "$@"

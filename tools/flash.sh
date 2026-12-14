#!/usr/bin/env bash
# Compiles the sketch and uploads it to the board, without opening the Arduino IDE.
#
#   tools/flash.sh                  compile and upload (finds the board's USB port)
#   tools/flash.sh --port PORT      upload to a specific port, e.g. /dev/cu.usbserial-1140
#   tools/flash.sh --monitor        upload, then show the board's serial output (Ctrl-C to quit)
#   tools/flash.sh --compile-only   just check that it builds
#
# Board settings come from sketch.yaml. Uses arduino-cli: the one on your PATH,
# $ARDUINO_CLI, or the copy inside the Arduino IDE app.
set -euo pipefail

SKETCH_DIR="$(cd "$(dirname "$0")/.." && pwd)"
PORT="${PORT:-}"
MONITOR=0
UPLOAD=1

while [ $# -gt 0 ]; do
  case "$1" in
    --port) PORT="$2"; shift 2 ;;
    --monitor) MONITOR=1; shift ;;
    --compile-only) UPLOAD=0; shift ;;
    -h|--help) sed -n '2,10p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "Unknown option: $1 (see --help)" >&2; exit 2 ;;
  esac
done

# Find arduino-cli
CLI="${ARDUINO_CLI:-}"
if [ -z "$CLI" ]; then
  if command -v arduino-cli >/dev/null; then
    CLI=arduino-cli
  else
    for candidate in \
      "/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli" \
      "$HOME/Applications/Arduino IDE.app/Contents/Resources/app/lib/backend/resources/arduino-cli"; do
      if [ -x "$candidate" ]; then CLI="$candidate"; break; fi
    done
  fi
fi
if [ -z "$CLI" ]; then
  echo "Can't find arduino-cli. Install the Arduino IDE or arduino-cli, or set ARDUINO_CLI." >&2
  exit 1
fi

if [ ! -f "$SKETCH_DIR/secrets.h" ]; then
  echo "secrets.h is missing: copy secrets.example.h to secrets.h and fill it in." >&2
  exit 1
fi

if [ "$UPLOAD" = 0 ]; then
  exec "$CLI" compile "$SKETCH_DIR"
fi

# Find the board: a USB serial adapter (CH340, CP210x, ...) or the ESP32-S3's own USB port
if [ -z "$PORT" ]; then
  ports=()
  for p in /dev/cu.usbserial-* /dev/cu.wchusbserial* /dev/cu.SLAB_USBtoUART* /dev/ttyUSB* /dev/ttyACM*; do
    [ -e "$p" ] && ports+=("$p")
  done
  if [ ${#ports[@]} -eq 1 ]; then
    PORT="${ports[0]}"
  else
    if [ ${#ports[@]} -eq 0 ]; then
      echo "No board found. Plug it in, or pass --port. Serial ports right now:" >&2
    else
      echo "More than one possible board. Pick one with --port:" >&2
    fi
    "$CLI" board list >&2
    exit 1
  fi
fi

if command -v lsof >/dev/null && holder=$(lsof -t "$PORT" 2>/dev/null) && [ -n "$holder" ]; then
  echo "$PORT is in use by: $(ps -o comm= -p $holder | xargs -n1 basename | sort -u | tr '\n' ' ')" >&2
  echo "Close it first (usually the Arduino IDE's Serial Monitor) and try again." >&2
  exit 1
fi

echo "Uploading to $PORT"
"$CLI" compile --upload --port "$PORT" "$SKETCH_DIR"

if [ "$MONITOR" = 1 ]; then
  exec "$CLI" monitor --port "$PORT" --config baudrate=115200
fi

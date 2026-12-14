#!/usr/bin/env bash
# Picture manager for the display. Sets up Pillow in tools/pictures/.venv on first run.
#   tools/pictures/pictures.sh          open the manager in your browser
#   tools/pictures/pictures.sh build    regenerate images.h from pictures/
set -euo pipefail
DIR="$(cd "$(dirname "$0")" && pwd)"
if [ ! -x "$DIR/.venv/bin/python" ]; then
  echo "Setting up Pillow in tools/pictures/.venv (one time)..."
  python3 -m venv "$DIR/.venv"
  "$DIR/.venv/bin/pip" install -q -r "$DIR/requirements.txt"
fi
exec "$DIR/.venv/bin/python" "$DIR/pictures.py" "$@"

#!/usr/bin/env bash
# Picture manager for the display. Installs its Python libraries (requirements.txt) into tools/pictures/.venv.
#   tools/pictures/pictures.sh          open the manager in your browser
#   tools/pictures/pictures.sh build    regenerate images.h from pictures/
set -euo pipefail
DIR="$(cd "$(dirname "$0")" && pwd)"
if [ ! -x "$DIR/.venv/bin/python" ]; then
  echo "Setting up tools/pictures/.venv (one time)..."
  python3 -m venv "$DIR/.venv"
fi
# (Re)install when requirements.txt is new or has changed
if [ ! -f "$DIR/.venv/.installed" ] || [ "$DIR/requirements.txt" -nt "$DIR/.venv/.installed" ]; then
  "$DIR/.venv/bin/pip" install -q -r "$DIR/requirements.txt"
  touch "$DIR/.venv/.installed"
fi
exec "$DIR/.venv/bin/python" "$DIR/pictures.py" "$@"

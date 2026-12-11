#!/usr/bin/env sh
# One validated decoder build; same compiler/simulator path as make.
set -eu
if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
    echo "usage: $0 source.pld [output-dir]" >&2
    exit 2
fi
PROJECT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
if [ "$#" -eq 2 ]; then
    exec "${PYTHON:-python3}" "$PROJECT_DIR/validation/build.py" --source "$1" --output "$2"
fi
exec "${PYTHON:-python3}" "$PROJECT_DIR/validation/build.py" --source "$1"

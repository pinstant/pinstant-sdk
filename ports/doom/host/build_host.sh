#!/bin/sh
# Build the PC test harness: sh host/build_host.sh <out.exe>   (from ports/doom)
# Test only: the console build is `pin build ports/doom`.
set -e
PYTHON=${PYTHON:-python3}
command -v "$PYTHON" >/dev/null 2>&1 || PYTHON=python
exec "$PYTHON" host/build_host.py "$@"

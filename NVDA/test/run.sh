#!/bin/sh
# Test the NVDA driver on Linux against stand-in NVDA modules (test/fakenvda):
# builds the engine as a shared library, loads it as lib/orpheus64.dll.
# Needs the Orpheus data: set ORPHEUS_DIR to the install (LANGUAGE, SFX).
set -e
cd "$(dirname "$0")"
: "${ORPHEUS_DIR:=/home/claude/orig/ORPHEUS}"
rm -rf build && mkdir -p build/orpheus/lib
cp ../addon/synthDrivers/orpheus/__init__.py build/orpheus/
gcc -std=c89 -O2 -shared -fPIC -DORP_BUILD_DLL -fvisibility=hidden -I../../include -o build/orpheus/lib/orpheus64.dll ../../src/*.c
cp -r "$ORPHEUS_DIR/LANGUAGE" "$ORPHEUS_DIR/sfx" build/orpheus/lib/
python3 test_driver.py
python3 stress.py

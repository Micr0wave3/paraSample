#!/usr/bin/env bash
# Builds firmware/panel and runs its tests on the PC (see test_c.sh), then
# compares the screen pictures with docs/screens (see screen_images.py).
tools="$(dirname "$0")"
bash "$tools/test_c.sh" firmware/panel || exit 1
exec python "$tools/screen_images.py" check "$tools/../firmware/panel/build"

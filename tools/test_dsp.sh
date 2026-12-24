#!/usr/bin/env bash
# Builds firmware/dsp and runs its tests. See test_c.sh.
exec bash "$(dirname "$0")/test_c.sh" firmware/dsp

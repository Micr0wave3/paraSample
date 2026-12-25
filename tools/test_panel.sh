#!/usr/bin/env bash
# Builds firmware/panel and runs its tests on the PC. See test_c.sh.
exec bash "$(dirname "$0")/test_c.sh" firmware/panel

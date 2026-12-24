#!/usr/bin/env bash
# Builds firmware/protocol and runs its tests. See test_c.sh.
exec bash "$(dirname "$0")/test_c.sh" firmware/protocol

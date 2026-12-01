#!/bin/sh
# Files: DinguxCommander, a file manager, opened at the card's root.

cd "$(dirname "$0")" || exit 1

HOME="$SDCARD_PATH"
./DinguxCommander

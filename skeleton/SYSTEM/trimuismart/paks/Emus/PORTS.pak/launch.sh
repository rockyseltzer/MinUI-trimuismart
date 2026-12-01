#!/bin/sh
# Ports: runs a port's start script, a .sh file in "Roms/Ports (PORTS)".
# The script runs from its own folder, with PORT_DIR set to that folder and
# HOME to .userdata/trimuismart, and draws to /dev/fb0 itself. Its output goes
# to .userdata/trimuismart/logs/PORTS.txt. When it exits, MinUI comes back.
# A port packaged as a .pak folder (with its own launch.sh) skips this and
# runs directly.

ROM="$1"
EMU_TAG=$(basename "$(dirname "$0")" .pak)
PORT_DIR="$(cd "$(dirname "$ROM")" && pwd)"
export PORT_DIR
mkdir -p "$SAVES_PATH/$EMU_TAG"
HOME="$USERDATA_PATH"
export HOME
cd "$PORT_DIR" || exit 1
sh "$ROM" >"$LOGS_PATH/$EMU_TAG.txt" 2>&1

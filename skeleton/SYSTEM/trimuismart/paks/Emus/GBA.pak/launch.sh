#!/bin/sh
# GBA.pak: Game Boy Advance. Starts minarch with the gpsp core.
# CPU_AUTO_MIN (kHz) is the lowest CPU speed for Overclock: Auto.

EMU_EXE=gpsp
export CPU_AUTO_MIN=480000

EMU_TAG=$(basename "$(dirname "$0")" .pak)
ROM="$1"
mkdir -p "$BIOS_PATH/$EMU_TAG"
mkdir -p "$SAVES_PATH/$EMU_TAG"
HOME="$USERDATA_PATH"
cd "$HOME" || exit 1
minarch.elf "$CORES_PATH/${EMU_EXE}_libretro.so" "$ROM" &> "$LOGS_PATH/$EMU_TAG.txt"

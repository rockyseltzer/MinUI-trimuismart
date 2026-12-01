#!/bin/sh
# SFC02.pak: SNES, with the lighter Snes9x 2002 core (Options > Frontend > Emulator).
# Starts minarch with the snes9x2002 core. CPU_AUTO_MIN (kHz) is the lowest CPU speed
# for Overclock: Auto.

EMU_EXE=snes9x2002
export CPU_AUTO_MIN=600000
CORES_PATH=$(dirname "$0")
export MINARCH_DEFAULT_CFG="$CORES_PATH/default.cfg"

EMU_TAG=$(basename "$(dirname "$0")" .pak)
ROM="$1"
HOME="$USERDATA_PATH"
cd "$HOME" || exit 1
minarch.elf "$CORES_PATH/${EMU_EXE}_libretro.so" "$ROM" &> "$LOGS_PATH/$EMU_TAG.txt"

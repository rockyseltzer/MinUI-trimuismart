#!/bin/sh
# CPS1.pak: CPS-1. Starts minarch with the fbalpha2012_cps1 core.
# CPU_AUTO_MIN (kHz) is the lowest CPU speed for Overclock: Auto.

EMU_EXE=fbalpha2012_cps1
export CPU_AUTO_MIN=816000
CORES_PATH=$(dirname "$0")

EMU_TAG=$(basename "$(dirname "$0")" .pak)
ROM="$1"
mkdir -p "$SAVES_PATH/$EMU_TAG"
HOME="$USERDATA_PATH"
cd "$HOME" || exit 1
minarch.elf "$CORES_PATH/${EMU_EXE}_libretro.so" "$ROM" &> "$LOGS_PATH/$EMU_TAG.txt"

#!/bin/sh
# SFC.pak: Super Nintendo. Starts minarch with the snes9x2005_plus core.
# CPU_AUTO_MIN (kHz) is the lowest CPU speed for Overclock: Auto.

EMU_EXE=snes9x2005_plus
export CPU_AUTO_MIN=720000

EMU_TAG=$(basename "$(dirname "$0")" .pak)
ROM="$1"
mkdir -p "$BIOS_PATH/$EMU_TAG"
mkdir -p "$SAVES_PATH/$EMU_TAG"
export MINARCH_CORES="SFC=Snes9x 2005 Plus;SFC02=Snes9x 2002"
MINARCH_CORE_FILE="$USERDATA_PATH/cores/$EMU_TAG/$(basename "$ROM").txt"
export MINARCH_CORE_FILE
export MINARCH_CORE_NOW="$EMU_TAG"
mkdir -p "$(dirname "$MINARCH_CORE_FILE")"
if [ -f "$MINARCH_CORE_FILE" ]; then
	ALT=$(cat "$MINARCH_CORE_FILE")
	ALT_LAUNCH="$SDCARD_PATH/Emus/$PLATFORM/$ALT.pak/launch.sh"
	if [ "$ALT" != "$EMU_TAG" ] && [ -f "$ALT_LAUNCH" ]; then
		export MINARCH_CORE_NOW="$ALT"
		exec "$ALT_LAUNCH" "$ROM"
	fi
fi

HOME="$USERDATA_PATH"
cd "$HOME" || exit 1
minarch.elf "$CORES_PATH/${EMU_EXE}_libretro.so" "$ROM" &> "$LOGS_PATH/$EMU_TAG.txt"

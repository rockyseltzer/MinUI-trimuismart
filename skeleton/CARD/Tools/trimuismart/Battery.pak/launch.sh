#!/bin/sh
# Battery: shows the battery graph (battery.elf).

cd "$(dirname "$0")" || exit 1
./battery.elf

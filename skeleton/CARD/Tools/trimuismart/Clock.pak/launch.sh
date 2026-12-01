#!/bin/sh
# Clock: sets the date and time (clock.elf).

cd "$(dirname "$0")" || exit 1
./clock.elf

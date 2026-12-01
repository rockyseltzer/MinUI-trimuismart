#!/bin/sh
# Hardware.pak: the chips on this TRIMUI Smart, one per row, read from the
# device itself. Parts named in the database below show their names; anything
# else shows its raw ID, so other board revisions and clones can be identified.
# Read-only: it doesn't power up the radio or write anything but its log.
# info.elf (workspace/all/info) draws the page.

set -x
PAK_DIR="$(cd "$(dirname "$0")" && pwd)"
PAK_NAME="$(basename "$PAK_DIR")"
PAK_NAME="${PAK_NAME%.*}"

rm -f "$LOGS_PATH/$PAK_NAME.txt"
exec >>"$LOGS_PATH/$PAK_NAME.txt"
exec 2>&1

cd "$PAK_DIR" || exit 1
export PATH="$PAK_DIR/bin/$PLATFORM:$PAK_DIR/bin:$PATH"

parts() {
    cat <<'PARTS'
chip	12C0	Allwinner V3 (sun8iw8)
panel	ST7789 RGB init B	Sitronix ST7789V
panel	ILI9340X RGB init BOE	Ilitek ILI9340X (BOE)
sdio	0x024c:0xd723	Realtek RTL8723DS
sdio	0x0020:0x2281	XRadio XR819
sdio	0x0020:0x2282	XRadio XR829
dram	2	DDR2
dram	3	DDR3
dram	6	LPDDR2
dram	7	LPDDR3
sd	0x000001	Panasonic
sd	0x000002	Toshiba
sd	0x000003	SanDisk
sd	0x00001b	Samsung
sd	0x00001d	ADATA
sd	0x000027	Phison
sd	0x000028	Lexar
sd	0x000031	Silicon Power
sd	0x000041	Kingston
sd	0x000074	Transcend
sd	0x000076	Patriot
sd	0x000082	Sony
sd	0x00009c	Angelbird
PARTS
}

lookup() {
    parts | grep -v '^#' | awk -F '\t' -v k="$1" -v v="$2" '$1 == k && $2 == v { print $3; exit }'
}

script() {
    echo "$1" >/sys/class/script/dump 2>/dev/null
    awk -v k="$2" '$1 == k { v = $3; for (i = 4; i <= NF; i++) v = v " " $i; gsub(/"/, "", v); print v; exit }' \
        /sys/class/script/dump 2>/dev/null
}

ROWS=/tmp/hardware-rows
: >"$ROWS"
row() {
    printf '%s\t%s\n' "$1" "${2:-Unknown}" >>"$ROWS"
}

sid0=$(devmem 0x01C23800 32)
sid=""
for i in 1 2 3; do
    sid="$sid$(devmem $((0x01C23800 + i * 4)) 32 | sed 's/^0x//')"
done
chip_key=$(printf '%04X' $(( (sid0 >> 16) & 0xffff )))
chip=$(lookup chip "$chip_key")
row "Chip" "${chip:-Unknown, ID $chip_key}"

cores=0
for c in /sys/devices/system/cpu/cpu[0-9]*; do
    [ -d "$c" ] && cores=$((cores + 1))
done
part=$(awk -F ': ' '/^CPU part/ { print $2; exit }' /proc/cpuinfo)
variant=$(awk -F ': ' '/^CPU variant/ { print $2; exit }' /proc/cpuinfo)
rev=$(awk -F ': ' '/^CPU revision/ { print $2; exit }' /proc/cpuinfo)
case "$part" in
0xc07) cpu="Cortex-A7" ;;
0xc05) cpu="Cortex-A5" ;;
0xc09) cpu="Cortex-A9" ;;
*) cpu="ARM part $part" ;;
esac
row "CPU" "$cpu r$(( variant ))p$rev, $cores core$([ "$cores" -gt 1 ] && echo s)"
cur=$(cat /sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq 2>/dev/null)
max=$(cat /sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_max_freq 2>/dev/null)
row "Clock" "$(( cur / 1000 )) MHz, max $(( max / 1000 ))"

mem_kb=$(awk '/^MemTotal/ { print $2 }' /proc/meminfo)
mem=1
while [ $(( mem * 1024 )) -lt "$mem_kb" ]; do
    mem=$(( mem * 2 ))
done
mem="${mem}MB"
dram_type=$(script dram_para dram_type)
dram_clk=$(script dram_para dram_clk)
dram=$(lookup dram "$dram_type")
row "RAM" "${mem%MB} MB ${dram:-type $dram_type} $dram_clk MHz"
free_kb=$(awk '/^(MemFree|Buffers|Cached):/ { s += $2 } END { print s }' /proc/meminfo)
row "Free RAM" "$(( free_kb / 1024 )) MB"

panel_line=$(grep -m1 -o '[A-Z0-9]* RGB init [A-Za-z0-9]*' "$LOGS_PATH/initrd.txt" 2>/dev/null)
[ -z "$panel_line" ] && panel_line=$(dmesg | grep -m1 -o '[A-Z0-9]* RGB init [A-Za-z0-9]*')
panel=$(lookup panel "$panel_line")
w=$(script lcd0_para lcd_x)
h=$(script lcd0_para lcd_y)
row "Panel" "${panel:-${panel_line:-Unknown}} ${w}x$h"

row "Storage" "Hidden (SD boot)"
C=""
for c in /sys/bus/mmc/devices/mmc0:*; do
    [ -e "$c" ] && C=$c && break
done
if [ -n "$C" ]; then
    manfid=$(cat "$C/manfid")
    maker=$(lookup sd "$manfid")
    size_mb=$(( $(cat /sys/block/mmcblk0/size) / 2048 ))
    if [ "$size_mb" -ge 1024 ]; then
        size="$(( size_mb / 1024 )).$(( size_mb % 1024 * 10 / 1024 )) GB"
    else
        size="$size_mb MB"
    fi
    row "SD card" "${maker:-Maker $manfid} $(cat "$C/name") $size"
    row "SD made" "$(cat "$C/date")"
fi

if [ -d /sys/class/net/wlan0 ]; then
    wifi=""
    for d in /sys/bus/sdio/devices/*; do
        [ -f "$d/vendor" ] || continue
        key="$(cat "$d/vendor"):$(cat "$d/device")"
        wifi=$(lookup sdio "$key")
        [ -z "$wifi" ] && wifi="Unknown, SDIO $key"
        break
    done
    row "Wi-Fi" "${wifi:-Unknown}"
    row "Wi-Fi MAC" "$(tr 'a-f' 'A-F' </sys/class/net/wlan0/address)"
else
    row "Wi-Fi" "Off (turn on in Wi-Fi)"
fi
if hciconfig hci0 2>/dev/null | grep -q "UP RUNNING"; then
    info=$(hciconfig -a hci0 2>/dev/null)
    maker=$(echo "$info" | sed -n 's/.*Manufacturer: \(.*\) ([0-9]*).*/\1/p' | sed 's/ Semiconductor Corporation//; s/ Corporation//')
    hci=$(echo "$info" | sed -n 's/.*HCI Version: \([0-9.]*\).*/\1/p')
    row "Bluetooth" "${maker:-Unknown}, HCI $hci"
    row "BT address" "$(echo "$info" | sed -n 's/.*BD Address: \([0-9A-F:]*\).*/\1/p')"
else
    row "Bluetooth" "Off (turn on in Bluetooth)"
fi

B=/sys/class/power_supply/lradc_battery
if [ -d "$B" ]; then
    mv=$(cat "$B/voltage_now")
    row "Battery" "$(( mv / 1000 )).$(printf '%02d' $(( mv % 1000 / 10 ))) V, $(cat "$B/capacity")%, $(awk '{ print tolower($0) }' "$B/status")"
fi

row "Kernel" "$(uname -r) $(uname -v | awk '{ print $1 ", " $3 " " $4 " " $NF }')"
uboot=$(dd if=/dev/mmcblk0 bs=512 skip=80 count=1600 2>/dev/null | grep -a -m1 -o 'U-Boot 20[0-9][0-9]\.[0-9]*[-a-z0-9]*')
uboot=${uboot#U-Boot }
row "U-Boot" "${uboot%%-*} $(echo "$uboot" | grep -o 'g[0-9a-f]\{7\}')"
case "$(sed -n 's/.*bootsrc=\([a-z]*\).*/\1/p' /proc/cmdline)" in
fat) row "Boot" "SD card files" ;;
raw) row "Boot" "SD card fallback copy" ;;
*) row "Boot" "Unknown" ;;
esac
row "ID" "$sid"

cat "$ROWS"
"$PAK_DIR/info.elf" "Hardware" "$ROWS"
rm -f "$ROWS"

#!/bin/sh
# Power up the Bluetooth radio and start BlueZ 5.66 + bluez-alsa v4.
# Started in the background by MinUI.pak/launch.sh at boot when Bluetooth.pak's
# "Start on boot" is on, otherwise by Bluetooth.pak when it first needs it.
# Does nothing if the stack is already up. The root filesystem is a RAM layer
# over the card's squashfs, so the files written here last until power-off.
# Logs go to LOGS_PATH.
BT="$(cd "$(dirname "$0")" && pwd)"
LOG="${LOGS_PATH:-/tmp}"
mkdir -p "$LOG"
[ -d "$BT" ] || exit 0
[ -n "$(pidof bluealsa4)" ] && [ -e /sys/class/bluetooth/hci0 ] && exit 0
chmod +x "$BT"/bluealsa4 "$BT"/bluealsa-cli "$BT"/bluetoothd 2>/dev/null
exec >"$LOG/btstack-boot.txt" 2>&1
echo "$(date): starting"

STORE="$USERDATA_PATH/Bluetooth/pairings.tar"
mkdir -p /etc/lib/bluetooth
[ -f "$STORE" ] && tar -xf "$STORE" -C /etc/lib/bluetooth && echo "pairings restored"

cat >/usr/share/alsa/alsa.conf.d/20-bluealsa.conf <<V4
pcm_type.bluealsa { lib "$BT/libasound_module_pcm_bluealsa.so" }
ctl_type.bluealsa { lib "$BT/libasound_module_ctl_bluealsa.so" }
V4
cp "$BT/bluealsa-dbus.conf" /etc/dbus-1/system.d/bluealsa.conf

mkdir -p /var/lib/dbus /var/run/dbus
dbus-uuidgen --ensure
dbus-daemon --system

conf=$(devmem 0x01C20824 32)
devmem 0x01C20824 32 "$(printf '0x%08X' $(( (conf & 0xfffff0ff) | 0x00000100 )))"
data=$(devmem 0x01C20834 32)
devmem 0x01C20834 32 "$(printf '0x%08X' $(( data | 0x00000004 )))"
sleep 1
conf=$(devmem 0x01C20870 32)
devmem 0x01C20870 32 "$(printf '0x%08X' $(( (conf & 0xf0ffffff) | 0x01000000 )))"
sleep 1
data=$(devmem 0x01C2087C 32)
devmem 0x01C2087C 32 "$(printf '0x%08X' $(( (data & 0xffffbfff) | 0x00004000 )))"
sleep 1
killall rtk_hciattach 2>/dev/null
rtk_hciattach -n -s 115200 ttyS1 rtk_h5 >"$LOG/btstack-hciattach.txt" 2>&1 &
HCIATTACH=$!
i=0
while [ ! -e /sys/class/bluetooth/hci0 ] && [ "$i" -lt 100 ]; do
    sleep 0.1; i=$((i + 1))
done
[ -e /sys/class/bluetooth/hci0 ] || { echo "$(date): no hci0"; kill "$HCIATTACH" 2>/dev/null; exit 1; }
hciconfig hci0 up
echo "$(date): hci0 up after $i tries"

"$BT/bluetoothd" -n >"$LOG/btstack-bluetoothd.txt" 2>&1 &
sleep 2
LD_LIBRARY_PATH="$BT" nice -n -15 "$BT/bluealsa4" -p a2dp-source \
    --sbc-quality=low --a2dp-force-mono >"$LOG/btstack-bluealsa.txt" 2>&1 &
sleep 1

[ -x "$BT/bt-volume-sync.sh" ] && "$BT/bt-volume-sync.sh" >/dev/null 2>&1 &

echo "$(date): bluetoothd=$(pidof bluetoothd) bluealsa4=$(pidof bluealsa4)"

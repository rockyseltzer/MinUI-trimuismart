#!/bin/sh
# USB Storage.pak: the SD card as a USB drive on a computer.
#
# MinUI runs from a file on the card (the root filesystem), so the card can't
# go to the computer while MinUI is running. This asks, leaves a flag and
# restarts; the initrd (boot/init, usb_storage) then hands the card over before
# anything mounts it, shows its own screens, and starts MinUI when the drive is
# ejected, the cable comes out, or B is pressed. Nothing sleeps meanwhile.

set -x
PAK_DIR="$(dirname "$0")"
PAK_NAME="$(basename "$PAK_DIR")"
PAK_NAME="${PAK_NAME%.*}"

rm -f "$LOGS_PATH/$PAK_NAME.txt"
exec >>"$LOGS_PATH/$PAK_NAME.txt"
exec 2>&1

cd "$PAK_DIR" || exit 1
export PATH="$PAK_DIR/bin/$PLATFORM:$PAK_DIR/bin:$PATH"
UI_FONT="$SDCARD_PATH/.system/res/font1.ttf"
FLAG="$USERDATA_PATH/usb-storage"

cleanup() {
    rm -f /tmp/stay_awake
}
trap cleanup EXIT
trap 'exit 1' INT TERM HUP QUIT
echo 1 >/tmp/stay_awake

minui-presenter --font-default "$UI_FONT" --timeout 0 --message "Restart to use the SD card
as a USB drive on a computer?" \
    --confirm-button A --confirm-text "RESTART" --confirm-show \
    --cancel-button B --cancel-text "CANCEL" --cancel-show || exit 0

touch "$FLAG"
date +'%F %T' >"$DATETIME_PATH"
sync
reboot

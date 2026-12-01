#!/bin/sh
# Cheat Downloader.pak: install cheat files (.cht) for your games from the
# libretro database. bin/arm/cheat_manager is nborodikhin's
# nextui-cheat-downloader-alt (MIT), built for the TRIMUI
# Smart by tools/cheat-downloader/build.sh.
#
# The first run downloads the database (the libretro-database repository as
# a zip, about 170 MB) to .userdata/trimuismart/Cheat Downloader, and indexes
# it; later runs check for a newer one. A libretro-database-*.zip at the card
# root is used instead of downloading. Cheats go in Cheats/<TAG>/, where the
# in-game menu's Options > Cheats finds them.
#
# The TRIMUI Smart has no CA certificates, so res/cacert.pem goes with curl.
# TLS needs the right date, so the clock is set over NTP first, as Sync Clock
# does.

set -x
PAK_DIR="$(cd "$(dirname "$0")" && pwd)"
PAK_NAME="$(basename "$PAK_DIR")"
PAK_NAME="${PAK_NAME%.*}"

rm -f "$LOGS_PATH/$PAK_NAME.txt"
exec >>"$LOGS_PATH/$PAK_NAME.txt"
exec 2>&1

cd "$PAK_DIR" || exit 1
export PATH="$PAK_DIR/bin/arm:$PAK_DIR/bin/$PLATFORM:$PATH"
export UI_FONT="$SDCARD_PATH/.system/res/font1.ttf"
export CURL_CA_BUNDLE="$PAK_DIR/res/cacert.pem"
export ROM_DIR="$SDCARD_PATH/Roms"
export CHEAT_DIR="$SDCARD_PATH/Cheats"
export CACHE_DIR="$USERDATA_PATH/$PAK_NAME"
export HIDDEN_TAGS="PORTS CPS1 CPS2 NEOGEO GW P8 PKM"
NTP_SERVERS="162.159.200.123 216.239.35.0 216.239.35.4"

cleanup() {
    rm -f /tmp/stay_awake
    killall minui-presenter >/dev/null 2>&1
}

ntp_query() {
    ntpd -q -n -p "$1" &
    pid=$!
    i=0
    while kill -0 "$pid" 2>/dev/null; do
        if [ "$i" -ge 20 ]; then
            kill "$pid" 2>/dev/null
            wait "$pid"
            return 1
        fi
        sleep 0.5
        i=$((i + 1))
    done
    wait "$pid"
}

set_clock() {
    for server in $NTP_SERVERS; do
        if ntp_query "$server"; then
            mkdir -p "$(dirname "$DATETIME_PATH")"
            date +'%F %T' >"$DATETIME_PATH"
            return 0
        fi
    done
    return 1
}

main() {
    echo 1 >/tmp/stay_awake
    trap cleanup EXIT
    trap 'exit 1' INT TERM HUP QUIT
    mkdir -p "$CACHE_DIR" "$CHEAT_DIR"

    if ip -4 addr show wlan0 2>/dev/null | grep -q 'inet '; then
        minui-presenter --font-default "$UI_FONT" --message "Connecting" --timeout -1 &
        set_clock || echo "clock not set; TLS may fail if the date is wrong"
        killall minui-presenter >/dev/null 2>&1
    fi
    cheat_manager
}

main "$@"

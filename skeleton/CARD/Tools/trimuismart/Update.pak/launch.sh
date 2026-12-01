#!/bin/sh
# Update.pak (shown as "Update MinUI"): download the latest release over
# Wi-Fi and stage it.
#
# It asks GitHub for the latest release of the repository below, and compares
# its zip (MinUI-trimuismart-<date>-<n>.zip, the makefile's release name) with
# .system/version.txt. A newer one is downloaded to the card root as
# MinUI-update.zip, checked against GitHub's SHA-256, and installed by the
# initrd (boot/init) at the next start: everything except Bios, Roms and Saves
# is replaced, and from those only new files are added.
#
# The TRIMUI Smart has no CA certificates, so res/cacert.pem (Mozilla's, from
# Debian's ca-certificates) goes with curl. TLS needs the right date, so the
# clock is set over NTP first, as Sync Clock does.

set -x
PAK_DIR="$(dirname "$0")"
PAK_NAME="$(basename "$PAK_DIR")"
PAK_NAME="${PAK_NAME%.*}"

rm -f "$LOGS_PATH/$PAK_NAME.txt"
exec >>"$LOGS_PATH/$PAK_NAME.txt"
exec 2>&1

cd "$PAK_DIR" || exit 1
PAK_DIR="$(pwd)"
export PATH="$PAK_DIR/bin/arm:$PAK_DIR/bin/$PLATFORM:$PAK_DIR/bin:$PATH"
UI_FONT="$SDCARD_PATH/.system/res/font1.ttf"

REPO="rockyseltzer/MinUI-trimuismart"
API="https://api.github.com/repos/$REPO/releases/latest"
CA="$PAK_DIR/res/cacert.pem"
ZIP="$SDCARD_PATH/MinUI-update.zip"
PART="$ZIP.part"
STAGED="$USERDATA_PATH/update.txt"
RELEASE=/tmp/update-release.json
PROGRESS=/tmp/update-progress.json
NTP_SERVERS="162.159.200.123 216.239.35.0 216.239.35.4"

kill_presenter() {
    i=0
    while pgrep -f minui-presenter >/dev/null 2>&1 && [ "$i" -lt 10 ]; do
        killall minui-presenter >/dev/null 2>&1 || true
        killall -9 minui-presenter >/dev/null 2>&1 || true
        sleep 0.1
        i=$((i + 1))
    done
}

show_busy() {
    kill_presenter
    minui-presenter --font-default "$UI_FONT" --message "$1" --timeout -1 &
    sleep 0.2
}

show_result() {
    kill_presenter
    minui-presenter --font-default "$UI_FONT" --message "$1" --timeout 0 \
        --confirm-button A --confirm-text "OK" --confirm-show
}

ask() {
    kill_presenter
    minui-presenter --font-default "$UI_FONT" --message "$1" --timeout 0 \
        --confirm-button A --confirm-text "$2" --confirm-show \
        --cancel-button B --cancel-text "$3" --cancel-show
}

cleanup() {
    rm -f /tmp/stay_awake "$RELEASE" "$PROGRESS"
    [ -n "$CURL_PID" ] && kill "$CURL_PID" 2>/dev/null
    rm -f "$PART"
    kill_presenter
}

build_key() {
    echo "$1" | sed -n 's/^MinUI-trimuismart-\([0-9]\{8\}\)\(-dev\)\{0,1\}-\([0-9]\{1,3\}\)$/\1 \3/p' |
        awk '{ printf "%d%03d\n", $1, $2 }'
}

size_of() {
    wc -c <"$1" 2>/dev/null || echo 0
}

mb() {
    awk -v b="$1" 'BEGIN { printf "%.1f", b / 1048576 }'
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

restart() {
    show_busy "Restarting"
    date +'%F %T' >"$DATETIME_PATH"
    sync
    reboot
    sleep 10
}

battery_ok() {
    B=/sys/class/power_supply/lradc_battery
    [ -f "$B/capacity" ] || return 0
    cap=$(cat "$B/capacity")
    vbus=$(( ($(devmem 0x01C208A0 32) >> 14) & 1 ))
    echo "battery: $cap%, USB power $vbus"
    [ "$vbus" = 1 ] || [ "$cap" -ge 20 ]
}

offer_restart() {
    if ! battery_ok; then
        show_result "Battery too low to install.
Charge it to 20% or plug it in,
then open Update MinUI again."
        return
    fi
    if ask "Update downloaded.
Restart now to install it?" "RESTART" "CANCEL"; then
        restart
        return
    fi
    if ask "Delete the downloaded update?
If you keep it, it installs
the next time MinUI starts." "DELETE" "KEEP"; then
        rm -f "$ZIP" "$STAGED"
        sync
    fi
}

main() {
    echo 1 >/tmp/stay_awake
    trap cleanup EXIT
    trap 'exit 1' INT TERM HUP QUIT

    installed=$(head -n 1 "$SDCARD_PATH/.system/version.txt" 2>/dev/null)
    echo "installed: $installed"

    ip_address="$(ip -4 addr show wlan0 2>/dev/null | grep 'inet ' | awk '{print $2}' | cut -d/ -f1)"
    if [ -z "$ip_address" ]; then
        show_result "Wi-Fi not connected"
        return 1
    fi

    show_busy "Checking for updates"
    set_clock || echo "clock not set; TLS may fail if the date is wrong"

    code=$(curl -sS -m 30 --cacert "$CA" -H "Accept: application/vnd.github+json" \
        -o "$RELEASE" -w '%{http_code}' "$API")
    echo "GitHub: $code"
    if [ "$code" = 404 ]; then
        show_result "No releases published yet"
        return 1
    fi
    if [ "$code" != 200 ]; then
        show_result "Can't reach GitHub.
Check your connection."
        return 1
    fi

    asset=$(jq -c '[.assets[] | select((.name | test("^MinUI-trimuismart-[0-9]{8}-[0-9]+\\.zip$")))][0] // empty' "$RELEASE")
    if [ -z "$asset" ]; then
        show_result "The latest release has
no update zip"
        return 1
    fi
    name=$(echo "$asset" | jq -r '.name')
    latest=${name%.zip}
    url=$(echo "$asset" | jq -r '.browser_download_url')
    size=$(echo "$asset" | jq -r '.size')
    sha=$(echo "$asset" | jq -r '.digest // ""' | sed -n 's/^sha256://p')
    echo "latest: $latest, $size bytes, sha256 $sha"

    new_key=$(build_key "$latest")
    old_key=$(build_key "$installed")
    if [ -n "$new_key" ] && [ -n "$old_key" ] &&
        awk -v n="$new_key" -v o="$old_key" 'BEGIN { exit !(n <= o) }'; then
        show_result "No update needed.
You have the latest build:
$installed"
        return 0
    fi

    if [ -f "$ZIP" ] && [ "$(cat "$STAGED" 2>/dev/null)" = "$latest $sha" ]; then
        offer_restart
        return 0
    fi

    if ! ask "Update available
$latest
$(mb "$size") MB" "DOWNLOAD" "CANCEL"; then
        return 0
    fi

    free_mb=$(df -m "$SDCARD_PATH" | awk 'NR == 2 { print $4 }')
    need_mb=$(( size * 3 / 1048576 + 32 ))
    if [ -n "$free_mb" ] && [ "$free_mb" -lt "$need_mb" ]; then
        show_result "Not enough space on the SD card.
$need_mb MB free is needed."
        return 1
    fi

    rm -f "$PART"
    curl -sS -L -f -m 900 --cacert "$CA" -o "$PART" "$url" &
    CURL_PID=$!
    kill_presenter
    {
        printf '{"items":['
        n=0
        while [ $n -le 100 ]; do
            [ $n -gt 0 ] && printf ','
            printf '{"text":"Downloading update\\n%d%%"}' $n
            n=$((n + 1))
        done
        printf ']}'
    } >"$PROGRESS"
    minui-presenter --font-default "$UI_FONT" --file "$PROGRESS" --timeout -1 &
    shown=0
    while kill -0 "$CURL_PID" 2>/dev/null; do
        sleep 1
        got=$(size_of "$PART")
        pct=$(( size > 0 ? got * 100 / size : 0 ))
        while [ "$shown" -lt "$pct" ] && [ "$shown" -lt 100 ]; do
            killall -USR1 minui-presenter 2>/dev/null
            shown=$((shown + 1))
            usleep 40000
        done
    done
    wait "$CURL_PID"
    rc=$?
    CURL_PID=""
    echo "curl: $rc, $(size_of "$PART") bytes"
    if [ "$rc" != 0 ] || [ "$(size_of "$PART")" != "$size" ]; then
        rm -f "$PART"
        show_result "Download failed.
Check your connection."
        return 1
    fi

    show_busy "Checking the download"
    if [ -n "$sha" ] && [ "$(sha256sum "$PART" | cut -d' ' -f1)" != "$sha" ]; then
        rm -f "$PART"
        show_result "The download is damaged.
Try again."
        return 1
    fi
    if ! unzip -l "$PART" 2>/dev/null | grep -q ' MinUI.zip$'; then
        rm -f "$PART"
        show_result "The download isn't
a MinUI update"
        return 1
    fi

    mv -f "$PART" "$ZIP"
    echo "$latest $sha" >"$STAGED"
    sync
    offer_restart
    return 0
}

main "$@"

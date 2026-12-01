#!/bin/sh
# Bluetooth.pak — scan, pair, connect, and route audio over Bluetooth.
#
# btstack/start-stack.sh powers up the RTL8723DS's Bluetooth side (H5 on
# ttyS1) and starts BlueZ and bluez-alsa v4: at boot with "Start on boot" on,
# otherwise when this pak first needs them. The pak manages power, pairing,
# and audio routing.
#
# Audio routing works by pointing ALSA's default PCM at bluez-alsa.
# /etc/asound.conf is in the root filesystem's RAM layer, so every boot starts
# on the speaker; the speaker version (/etc/asound.conf.speaker) is put back
# when BT audio is turned off. Wi-Fi stays up: the chip shares its one antenna
# between them by itself (the driver's coexistence, as on the stock firmware).
# Pairings live in RAM too and are saved to the SD card (pairings.tar) when the
# pak exits.
#
# Every bluetoothctl step polls for its result (bt_wait_for) instead of
# sleeping a fixed time, so pairing/connecting finish as soon as they succeed.
#
# NOTE: A2DP adds latency (roughly 200 ms even with a constrained buffer). Fine
# for music, menus, and slower games; not recommended for twitchy action games.

set -x
PAK_DIR="$(cd "$(dirname "$0")" && pwd)"
PAK_NAME="$(basename "$PAK_DIR")"
PAK_NAME="${PAK_NAME%.*}"

rm -f "$LOGS_PATH/$PAK_NAME.txt"
exec >>"$LOGS_PATH/$PAK_NAME.txt"
exec 2>&1

cd "$PAK_DIR" || exit 1
export PATH="$PAK_DIR/bin/arm:$PAK_DIR/bin/$PLATFORM:$PAK_DIR/bin:$PATH"
UI_FONT="$SDCARD_PATH/.system/res/font1.ttf"

ASOUND=/etc/asound.conf
ASOUND_STOCK=/etc/asound.conf.speaker
BT_STORE="$USERDATA_PATH/Bluetooth/pairings.tar"
BOOT_FLAG="$USERDATA_PATH/Bluetooth/start-on-boot"
BTSTACK="$PAK_DIR/btstack"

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

show_message() {
    kill_presenter
    minui-presenter --font-default "$UI_FONT" --message "$1" --timeout "${2:-2}"
}

running() {
    [ -n "$(pidof "$1")" ]
}

bt_enabled() {
    running bluetoothd || return 1
    hciconfig hci0 2>/dev/null | grep -q "UP RUNNING" || return 1
    return 0
}

bt_wait_for() {
    _w=0
    while [ "$_w" -lt $(($3 * 2)) ]; do
        bluetoothctl info "$1" 2>/dev/null | grep -q "$2: yes" && return 0
        sleep 0.5
        _w=$((_w + 1))
    done
    return 1
}

bt_wait_adapter() {
    _w=0
    while [ "$_w" -lt $(($1 * 2)) ]; do
        bluetoothctl show 2>/dev/null | grep -q "Powered: yes" && return 0
        sleep 0.5
        _w=$((_w + 1))
    done
    return 1
}

stack_up() {
    running bluetoothd && [ -e /sys/class/bluetooth/hci0 ]
}

start_stack() {
    stack_up && return 0
    show_busy "Starting Bluetooth"
    sh "$BTSTACK/start-stack.sh"
    stack_up
}

bt_on() {
    start_stack || return 1
    hciconfig hci0 up 2>/dev/null
    if ! running bluetoothd; then
        "$BTSTACK/bluetoothd" -n >>"$LOGS_PATH/btstack-bluetoothd.txt" 2>&1 &
        _w=0
        while [ "$_w" -lt 10 ] && ! bluetoothctl show >/dev/null 2>&1; do
            sleep 0.5; _w=$((_w + 1))
        done
    fi
    echo "power on" | bluetoothctl >/dev/null 2>&1
    bt_wait_adapter 5
    bt_enabled
}

bt_off() {
    audio_bt_off
    stack_up || return 0
    ( echo "power off"; sleep 1; echo "quit" ) | bluetoothctl >/dev/null 2>&1
    hciconfig hci0 down 2>/dev/null
    return 0
}

save_pairings() {
    stack_up || return 0
    mkdir -p "$(dirname "$BT_STORE")"
    tar -cf "$BT_STORE.tmp" -C /etc/lib/bluetooth . && mv -f "$BT_STORE.tmp" "$BT_STORE"
    sync
}

connected_mac() {
    stack_up || return 0
    bluetoothctl paired-devices | grep '^Device ' | awk '{print $2}' | while read -r mac; do
        if bluetoothctl info "$mac" 2>/dev/null | grep -q "Connected: yes"; then
            echo "$mac"
            return
        fi
    done
}

device_name() {
    bluetoothctl info "$1" 2>/dev/null | grep '^\s*Name:' | sed 's/.*Name: //'
}

audio_bt_enabled() {
    grep -q "type bluealsa" "$ASOUND" 2>/dev/null
}

asound_writable() {
    if ! : >>"$ASOUND" 2>/dev/null; then
        grep ' / ' /proc/mounts
        return 1
    fi
    return 0
}

bt_set_volume() {
    [ -x "$BTSTACK/bluealsa-cli" ] || return 0
    _m="$(echo "$1" | tr ':' '_')"
    _i=0
    while [ "$_i" -lt 6 ]; do
        _pcm="$(LD_LIBRARY_PATH="$BTSTACK" "$BTSTACK/bluealsa-cli" list-pcms 2>/dev/null | grep "$_m" | grep sink | head -1)"
        [ -n "$_pcm" ] && break
        sleep 1; _i=$((_i + 1))
    done
    [ -z "$_pcm" ] && return 1
    LD_LIBRARY_PATH="$BTSTACK" "$BTSTACK/bluealsa-cli" soft-volume "$_pcm" n >/dev/null 2>&1
    _hw="$(amixer -c 0 sget 'Lineout volume' 2>/dev/null | grep -o '\[[0-9]*%\]' | head -1 | tr -d '[]%')"
    [ -z "$_hw" ] && _hw=50
    _v=$(( _hw * 127 / 100 ))
    [ "$_v" -lt 1 ] && _v=1
    [ "$_v" -gt 127 ] && _v=127
    LD_LIBRARY_PATH="$BTSTACK" "$BTSTACK/bluealsa-cli" volume "$_pcm" "$_v" >/dev/null 2>&1
    return 0
}

audio_bt_on() {
    mac="$1"
    [ -z "$mac" ] && mac="$(connected_mac)"
    if [ -z "$mac" ]; then
        show_message "Connect a device first" 2
        return 1
    fi
    if ! asound_writable; then
        show_message "Can't switch audio.
Restart and try again." 3
        return 1
    fi

    cat > "$ASOUND" << CONFEOF
# --- bluetooth audio (written by Bluetooth.pak, bluez-alsa v4) ---
pcm_type.bluealsa { lib "$BTSTACK/libasound_module_pcm_bluealsa.so" }
ctl_type.bluealsa { lib "$BTSTACK/libasound_module_ctl_bluealsa.so" }
pcm.!default {
    type plug
    slave.pcm {
        type bluealsa
        service "org.bluealsa"
        device "$mac"
        profile "a2dp"
    }
}
CONFEOF
    bt_set_volume "$mac"
    return 0
}

audio_bt_off() {
    if audio_bt_enabled && [ -f "$ASOUND_STOCK" ] && asound_writable; then
        cat "$ASOUND_STOCK" >"$ASOUND"
    fi
    return 0
}

main_screen() {
    list=/tmp/minui-list
    rm -f "$list" /tmp/minui-output

    mac="$(connected_mac)"
    if [ -n "$mac" ]; then
        cp "$PAK_DIR/res/settings.connected.json" "$list"
    else
        cp "$PAK_DIR/res/settings.json" "$list"
    fi

    if bt_enabled; then sed -i "s/IS_ENABLED/1/" "$list"; else sed -i "s/IS_ENABLED/0/" "$list"; fi
    if [ -f "$BOOT_FLAG" ]; then sed -i "s/IS_START_ON_BOOT/1/" "$list"; else sed -i "s/IS_START_ON_BOOT/0/" "$list"; fi
    if audio_bt_enabled; then sed -i "s/IS_AUDIO_BT/1/" "$list"; else sed -i "s/IS_AUDIO_BT/0/" "$list"; fi

    if [ -n "$mac" ]; then
        name="$(device_name "$mac")"
        [ -z "$name" ] && name="$mac"
        jq --arg n "$name" '(.settings[] | select(.name == "Device") | .options) = [$n]' \
            "$list" > "$list.tmp" && mv -f "$list.tmp" "$list"
    fi

    kill_presenter
    minui-list --font-default "$UI_FONT" --disable-auto-sleep --item-key settings --file "$list" \
        --format json --cancel-text "EXIT" --title "Bluetooth" \
        --write-location /tmp/minui-output --write-value state
}

scan_screen() {
    list=/tmp/minui-list
    rm -f "$list" /tmp/minui-output
    : > "$list"

    show_busy "Scanning for devices"
    (
        echo "scan on"
        _t=0; _same=0; _last=-1
        while [ "$_t" -lt 12 ]; do
            sleep 0.5
            _t=$((_t + 1))
            _n=$(bluetoothctl devices 2>/dev/null | grep -c '^Device ')
            if [ "$_n" = "$_last" ]; then _same=$((_same + 1)); else _same=0; _last=$_n; fi
            [ "$_t" -ge 6 ] && [ "$_same" -ge 4 ] && break
        done
        echo "scan off"; echo "quit"
    ) | bluetoothctl >/dev/null 2>&1

    _names() { grep '^Device ' | cut -d' ' -f3- | grep -vE '^([0-9A-Fa-f]{2}-){5}[0-9A-Fa-f]{2}$'; }
    bluetoothctl paired-devices | _names | sort -u > "$list.paired"
    bluetoothctl devices | _names | sort -u > "$list.rest"
    if [ -s "$list.paired" ]; then
        grep -vxF -f "$list.paired" "$list.rest" > "$list.new"
        mv -f "$list.new" "$list.rest"
    fi
    cat "$list.paired" "$list.rest" > "$list"
    rm -f "$list.paired" "$list.rest"

    if [ ! -s "$list" ]; then
        show_message "No devices found" 2
        return 1
    fi

    kill_presenter
    minui-list --font-default "$UI_FONT" --disable-auto-sleep --file "$list" --format text \
        --confirm-text "CONNECT" --title "Bluetooth devices" \
        --write-location /tmp/minui-output
}

forget_screen() {
    list=/tmp/minui-list
    rm -f "$list" /tmp/minui-output
    bluetoothctl paired-devices | grep '^Device ' | cut -d' ' -f3- | sort -u > "$list"

    if [ ! -s "$list" ]; then
        show_message "No paired devices" 2
        return 1
    fi

    kill_presenter
    minui-list --font-default "$UI_FONT" --disable-auto-sleep --file "$list" --format text \
        --confirm-text "FORGET" --title "Paired devices" \
        --write-location /tmp/minui-output
}

mac_for_name() {
    bluetoothctl devices | grep '^Device ' | while read -r _ mac name; do
        if [ "$name" = "$1" ]; then
            echo "$mac"
            return
        fi
    done
}

bt_connect() {
    (
        echo "connect $1"
        bt_wait_for "$1" Connected 15
        echo "quit"
    ) | bluetoothctl >/dev/null 2>&1
    bluetoothctl info "$1" 2>/dev/null | grep -q "Connected: yes"
}

connect_device() {
    name="$1"
    mac="$(mac_for_name "$name")"
    if [ -z "$mac" ]; then
        show_message "Could not resolve device" 2
        return 1
    fi

    if ! bluetoothctl info "$mac" 2>/dev/null | grep -q "Paired: yes"; then
        show_busy "Pairing with
$name"
        (
            echo "agent on"
            echo "default-agent"
            sleep 0.5
            echo "pair $mac"
            bt_wait_for "$mac" Paired 20 && { echo "trust $mac"; sleep 1; }
            echo "quit"
        ) | bluetoothctl >/dev/null 2>&1

        if ! bluetoothctl info "$mac" 2>/dev/null | grep -q "Paired: yes"; then
            show_message "Could not pair with
$name" 3
            return 1
        fi
        sleep 2
    fi

    show_busy "Connecting to
$name"
    if ! bt_connect "$mac"; then
        show_message "Failed to connect to
$name" 2
        return 1
    fi

    bt_set_volume "$mac"
    audio_bt_enabled && audio_bt_on "$mac"
    show_message "Connected to
$name" 2
    return 0
}

forget_device() {
    name="$1"
    mac="$(mac_for_name "$name")"
    [ -z "$mac" ] && return 1
    ( echo "remove $mac"; sleep 1; echo "quit" ) | bluetoothctl >/dev/null 2>&1
    show_message "Forgot
$name" 2
    return 0
}

cleanup() {
    save_pairings
    rm -f /tmp/stay_awake /tmp/minui-list /tmp/minui-output
    kill_presenter
}

main() {
    echo "1" >/tmp/stay_awake
    trap cleanup EXIT
    trap 'exit 1' INT TERM HUP QUIT

    for b in minui-list minui-presenter jq; do
        if ! command -v "$b" >/dev/null 2>&1; then
            show_message "$b not found" 2
            return 1
        fi
    done

    while true; do
        main_screen || break

        sel=""; en=""; bo=""; au=""
        jq -r '.settings[.selected].name,
               (.settings[] | select(.name == "Enable") | .options[.selected]),
               (.settings[] | select(.name == "Start on boot") | .options[.selected]),
               (.settings[] | select(.name == "Audio to Bluetooth") | .options[.selected])' \
            /tmp/minui-output > /tmp/minui-sel 2>/dev/null
        { read -r sel; read -r en; read -r bo; read -r au; } < /tmp/minui-sel
        rm -f /tmp/minui-sel

        case "$sel" in
        "Enable"|"Start on boot"|"Audio to Bluetooth")
            if [ "$bo" = "On" ]; then
                mkdir -p "$(dirname "$BOOT_FLAG")" && touch "$BOOT_FLAG"
            else
                rm -f "$BOOT_FLAG"
            fi
            sync

            if [ "$en" = "On" ]; then
                if ! bt_enabled; then
                    show_busy "Enabling Bluetooth"
                    bt_on || show_message "Failed to enable Bluetooth" 2
                fi
            else
                if bt_enabled; then
                    show_busy "Disabling Bluetooth"
                    bt_off
                fi
            fi

            if [ "$au" = "On" ]; then
                audio_bt_enabled || { show_busy "Routing audio to Bluetooth"; audio_bt_on; }
            else
                audio_bt_enabled && { show_busy "Routing audio to speaker"; audio_bt_off; }
            fi
            kill_presenter
            ;;
        "Connect a device")
            if ! bt_enabled; then
                show_busy "Enabling Bluetooth"
                bt_on || { show_message "Failed to enable Bluetooth" 2; continue; }
            fi
            if scan_screen; then
                name="$(cat /tmp/minui-output)"
                [ -n "$name" ] && connect_device "$name"
            fi
            kill_presenter
            ;;
        "Forget a device")
            start_stack || { show_message "Failed to start Bluetooth" 2; continue; }
            if forget_screen; then
                name="$(cat /tmp/minui-output)"
                [ -n "$name" ] && forget_device "$name"
            fi
            kill_presenter
            ;;
        esac
    done
}

main "$@"

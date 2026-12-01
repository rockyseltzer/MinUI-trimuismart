#!/bin/sh
# Wi-Fi: the Wi-Fi tool. Turns Wi-Fi on or off, lists networks, takes the
# password on the on-screen keyboard, saves it and connects.

set -x
PAK_DIR="$(dirname "$0")"
PAK_NAME="$(basename "$PAK_DIR")"
PAK_NAME="${PAK_NAME%.*}"

rm -f "$LOGS_PATH/$PAK_NAME.txt"
exec >>"$LOGS_PATH/$PAK_NAME.txt"
exec 2>&1

echo "$0" "$@"
cd "$PAK_DIR" || exit 1
mkdir -p "$USERDATA_PATH/$PAK_NAME"

export HOME="$USERDATA_PATH/$PAK_NAME"
export PATH="$PAK_DIR/bin/arm:$PAK_DIR/bin/$PLATFORM:$PAK_DIR/bin:$PATH"
UI_FONT="$SDCARD_PATH/.system/res/font1.ttf"

get_ssid_and_ip() {
    enabled="$(cat /sys/class/net/wlan0/operstate)"
    if [ "$enabled" != "up" ]; then
        return
    fi

    ssid=""
    ip_address=""

    for i in $(seq 1 5); do
        ssid="$(iw dev wlan0 link | grep SSID: | cut -d':' -f2- | sed -e 's/^[ \t]*//' -e 's/[ \t]*$//')"
        ip_address="$(ip addr show wlan0 | grep 'inet ' | awk '{print $2}' | cut -d'/' -f1)"

        if [ -n "$ip_address" ] && [ -n "$ssid" ]; then
            break
        fi
        sleep 1
    done

    if [ -z "$ssid" ]; then
        ssid="N/A"
    fi
    if [ -z "$ip_address" ]; then
        ip_address="N/A"
    fi

    printf "%s\t%s" "$ssid" "$ip_address"
}

sed_value() {
    printf '%s' "$1" | sed -e 's/[\\"]/\\&/g' | sed -e 's/[\\/&]/\\&/g'
}

main_screen() {
    minui_list_file="/tmp/minui-list"
    rm -f "$minui_list_file" "/tmp/minui-output"
    touch "$minui_list_file"

    template_file="$PAK_DIR/res/settings.json"

    start_on_boot=false
    if will_start_on_boot; then
        start_on_boot=true
    fi

    enabled=false
    ssid_and_ip=""
    if wifi-enabled; then
        enabled=true
        template_file="$PAK_DIR/res/settings.enabled.json"
    fi

    ssid_and_ip="$(get_ssid_and_ip)"
    if [ -n "$ssid_and_ip" ]; then
        ssid="$(echo "$ssid_and_ip" | cut -f1)"
        ip_address="$(echo "$ssid_and_ip" | cut -f2)"
        template_file="$PAK_DIR/res/settings.connected.json"
        if [ "$ip_address" = "N/A" ]; then
            template_file="$PAK_DIR/res/settings.no-ip.json"
        fi
    fi

    cp "$template_file" "$minui_list_file"
    if [ "$enabled" = true ]; then
        sed -i "s/IS_ENABLED/1/" "$minui_list_file"
    else
        sed -i "s/IS_ENABLED/0/" "$minui_list_file"
    fi
    if [ "$start_on_boot" = true ]; then
        sed -i "s/IS_START_ON_BOOT/1/" "$minui_list_file"
    else
        sed -i "s/IS_START_ON_BOOT/0/" "$minui_list_file"
    fi
    sed -i "s/NETWORK_SSID/$(sed_value "$ssid")/" "$minui_list_file"
    sed -i "s/NETWORK_IP_ADDRESS/$(sed_value "$ip_address")/" "$minui_list_file"

    kill_presenter
    minui-list --font-default "$UI_FONT" --disable-auto-sleep --item-key settings --file "$minui_list_file" --format json --cancel-text "EXIT" --title "Wi-Fi" --write-location /tmp/minui-output --write-value state
}

networks_screen() {
    minui_list_file="/tmp/minui-list"
    rm -f "$minui_list_file" "/tmp/minui-output"
    touch "$minui_list_file"

    show_message "Scanning for networks" forever
    DELAY=30

    for i in $(seq 1 "$DELAY"); do
        iw dev wlan0 scan | grep SSID: | cut -d':' -f2- | sed -e 's/^[ \t]*//' -e 's/[ \t]*$//' | sort -u >>"$minui_list_file"
        if [ -s "$minui_list_file" ]; then
            break
        fi
        sleep 1
    done

    kill_presenter
    minui-list --font-default "$UI_FONT" --disable-auto-sleep --file "$minui_list_file" --format text --confirm-text "CONNECT" --title "Wi-Fi networks" --write-location /tmp/minui-output
}

saved_networks_screen() {
    minui_list_file="/tmp/minui-list"
    rm -f "$minui_list_file" "/tmp/minui-output"
    touch "$minui_list_file"

    if [ ! -f "$SDCARD_PATH/wifi.txt" ]; then
        show_message "No wifi.txt file found" 2
        return 1
    fi

    sed '/^#/d; /^$/d; s/:.*//' "$SDCARD_PATH/wifi.txt" >"$minui_list_file"

    if [ ! -s "$minui_list_file" ]; then
        show_message "No saved networks found" 2
        return 1
    fi

    kill_presenter
    minui-list --font-default "$UI_FONT" --disable-auto-sleep --file "$minui_list_file" --format text --title "Saved networks" --confirm-text "FORGET" --write-location /tmp/minui-output
}

saved_password() {
    S="$1:" awk 'index($0, ENVIRON["S"]) == 1 { sub(/\r$/, ""); print substr($0, length(ENVIRON["S"]) + 1); exit }' \
        "$SDCARD_PATH/wifi.txt" 2>/dev/null
}

forget_ssid() {
    S="$1:" awk 'index($0, ENVIRON["S"]) != 1' "$SDCARD_PATH/wifi.txt" >"$SDCARD_PATH/wifi.txt.tmp" &&
        mv "$SDCARD_PATH/wifi.txt.tmp" "$SDCARD_PATH/wifi.txt"
}

password_screen() {
    SSID="$1"

    rm -f "/tmp/minui-output"
    touch "$SDCARD_PATH/wifi.txt"
    initial_password="$(saved_password "$SSID")"

    kill_presenter
    minui-keyboard --title "Enter password" --initial-value "$initial_password" --write-location /tmp/minui-output
    exit_code=$?
    if [ "$exit_code" -eq 2 ]; then
        return 2
    fi
    if [ "$exit_code" -eq 3 ]; then
        return 3
    fi
    if [ "$exit_code" -ne 0 ]; then
        show_message "Error entering password" 2
        return 1
    fi

    password="$(cat /tmp/minui-output)"
    if [ -z "$password" ]; then
        show_message "Password cannot be empty" 2
        return 1
    fi

    forget_ssid "$SSID"
    {
        printf '%s:%s\n' "$SSID" "$password"
        cat "$SDCARD_PATH/wifi.txt"
    } >"$SDCARD_PATH/wifi.txt.tmp"
    mv "$SDCARD_PATH/wifi.txt.tmp" "$SDCARD_PATH/wifi.txt"
    return 0
}

kill_presenter() {
    i=0
    while pgrep -f minui-presenter >/dev/null 2>&1 && [ "$i" -lt 10 ]; do
        killall minui-presenter >/dev/null 2>&1 || true
        killall -9 minui-presenter >/dev/null 2>&1 || true
        sleep 0.1
        i=$((i + 1))
    done
}

show_message() {
    message="$1"
    seconds="$2"

    if [ -z "$seconds" ]; then
        seconds="forever"
    fi

    kill_presenter
    echo "$message" 1>&2
    if [ "$seconds" = "forever" ]; then
        minui-presenter --font-default "$UI_FONT" --message "$message" --timeout -1 &
        sleep 0.2
    else
        minui-presenter --font-default "$UI_FONT" --message "$message" --timeout "$seconds"
    fi
}

disable_start_on_boot() {
    sed -i "/${PAK_NAME}.pak-on-boot/d" "$SDCARD_PATH/.userdata/$PLATFORM/auto.sh"
    sync
    return 0
}

enable_start_on_boot() {
    if [ ! -f "$SDCARD_PATH/.userdata/$PLATFORM/auto.sh" ]; then
        echo '#!/bin/sh' >"$SDCARD_PATH/.userdata/$PLATFORM/auto.sh"
        echo '' >>"$SDCARD_PATH/.userdata/$PLATFORM/auto.sh"
    fi

    echo "test -f \"\$SDCARD_PATH/Tools/\$PLATFORM/$PAK_NAME.pak/bin/on-boot\" && \"\$SDCARD_PATH/Tools/\$PLATFORM/$PAK_NAME.pak/bin/on-boot\" # ${PAK_NAME}.pak-on-boot" >>"$SDCARD_PATH/.userdata/$PLATFORM/auto.sh"
    chmod +x "$SDCARD_PATH/.userdata/$PLATFORM/auto.sh"
    sync
    return 0
}

will_start_on_boot() {
    if grep -q "${PAK_NAME}.pak-on-boot" "$SDCARD_PATH/.userdata/$PLATFORM/auto.sh" >/dev/null 2>&1; then
        return 0
    fi
    return 1
}

write_config() {
    if ! write-config "${1:-true}"; then
        show_message "Can't save Wi-Fi settings.
Restart and try again." 3
        return 1
    fi
}

has_credentials() {
    grep -v '^[[:space:]]*#' "$SDCARD_PATH/wifi.txt" 2>/dev/null | grep -q '^[[:space:]]*[^:[:space:]][^:]*:'
}

wifi_off() {
    echo "Preparing to toggle wifi off"

    if ! write_config "false"; then
        return 1
    fi

    if ! service-off; then
        return 1
    fi
    return 0
}

wifi_on() {
    echo "Preparing to toggle wifi on"

    if ! write_config "true"; then
        return 1
    fi

    if ! service-on; then
        return 1
    fi

    if ! has_credentials; then
        show_message "No credentials found in wifi.txt" 2
        return 0
    fi

    DELAY=30
    for i in $(seq 1 "$DELAY"); do
        STATUS=$(cat "/sys/class/net/wlan0/operstate")
        if [ "$STATUS" = "up" ]; then
            break
        fi
        sleep 1
    done

    if [ "$STATUS" != "up" ]; then
        return 1
    fi
}

forget_network_loop() {
    next_screen="main"
    while true; do
        saved_networks_screen
        exit_code=$?
        if [ "$exit_code" -eq 2 ]; then
            break
        fi

        if [ "$exit_code" -eq 3 ]; then
            next_screen="exit"
            break
        fi

        if [ "$exit_code" -ne 0 ]; then
            next_screen="main"
            break
        fi

        SSID="$(cat /tmp/minui-output)"
        forget_ssid "$SSID"
        sync

        if ! wifi-enabled; then
            break
        fi

        show_message "Refreshing connection" forever

        if ! wifi_off; then
            show_message "Failed to disable Wi-Fi" 2
            break
        fi

        if ! wifi_on; then
            show_message "Failed to enable Wi-Fi" 2
            break
        fi
        break
    done

    kill_presenter
    echo "$next_screen" >/tmp/wifi-next-screen
}

network_loop() {
    if ! wifi-enabled; then
        show_message "Enabling Wi-Fi" forever
        if ! service-on; then
            show_message "Failed to enable Wi-Fi" 2
            return 1
        fi
    fi

    next_screen="main"
    while true; do
        networks_screen
        exit_code=$?
        if [ "$exit_code" -eq 2 ]; then
            break
        fi

        if [ "$exit_code" -eq 3 ]; then
            next_screen="exit"
            break
        fi

        if [ "$exit_code" -ne 0 ]; then
            show_message "Error selecting a network" 2
            next_screen="main"
            break
        fi

        SSID="$(cat /tmp/minui-output)"
        password_screen "$SSID"
        exit_code=$?
        if [ "$exit_code" -eq 2 ]; then
            continue
        fi

        if [ "$exit_code" -eq 3 ]; then
            next_screen="exit"
            break
        fi

        if [ "$exit_code" -ne 0 ]; then
            continue
        fi

        show_message "Connecting to $SSID" forever
        if ! wifi_on; then
            show_message "Failed to start Wi-Fi" 2
            break
        fi

        break
    done

    kill_presenter
    echo "$next_screen" >/tmp/wifi-next-screen
}

cleanup() {
    rm -f /tmp/stay_awake /tmp/wifi-next-screen
    kill_presenter
}

main() {
    echo "1" >/tmp/stay_awake
    trap cleanup EXIT
    trap 'exit 1' INT TERM HUP QUIT

    if ! command -v minui-keyboard >/dev/null 2>&1; then
        show_message "minui-keyboard not found" 2
        return 1
    fi

    if ! command -v minui-list >/dev/null 2>&1; then
        show_message "minui-list not found" 2
        return 1
    fi

    if ! command -v minui-presenter >/dev/null 2>&1; then
        show_message "minui-presenter not found" 2
        return 1
    fi

    chmod +x "$PAK_DIR/bin/arm/jq"
    chmod +x "$PAK_DIR/bin/$PLATFORM/minui-keyboard"
    chmod +x "$PAK_DIR/bin/$PLATFORM/minui-list"
    chmod +x "$PAK_DIR/bin/$PLATFORM/minui-presenter"

    while true; do
        main_screen
        exit_code=$?
        if [ "$exit_code" -ne 0 ]; then
            break
        fi

        output="$(cat /tmp/minui-output)"
        selected_index="$(echo "$output" | jq -r '.selected')"
        selection="$(echo "$output" | jq -r ".settings[$selected_index].name")"

        if [ "$selection" = "Enable" ] || [ "$selection" = "Start on boot" ]; then
            selected_option_index="$(echo "$output" | jq -r ".settings[0].selected")"
            selected_option="$(echo "$output" | jq -r ".settings[0].options[$selected_option_index]")"

            if [ "$selected_option" = "On" ]; then
                if ! wifi-enabled; then
                    show_message "Enabling Wi-Fi" forever
                    if ! wifi_on; then
                        show_message "Failed to enable Wi-Fi" 2
                        continue
                    fi
                fi
            else
                if wifi-enabled; then
                    show_message "Disabling Wi-Fi" forever
                    if ! wifi_off; then
                        show_message "Failed to disable Wi-Fi" 2
                        continue
                    fi
                fi
            fi

            selected_option_index="$(echo "$output" | jq -r ".settings[1].selected")"
            selected_option="$(echo "$output" | jq -r ".settings[1].options[$selected_option_index]")"

            if [ "$selected_option" = "On" ]; then
                if ! will_start_on_boot; then
                    show_message "Enabling start on boot" forever
                    if ! enable_start_on_boot; then
                        show_message "Failed to enable start on boot" 2
                        continue
                    fi
                fi
            else
                if will_start_on_boot; then
                    show_message "Disabling start on boot" forever
                    if ! disable_start_on_boot; then
                        show_message "Failed to disable start on boot" 2
                        continue
                    fi
                fi
            fi
        elif echo "$selection" | grep -q "^Connect to network$"; then
            network_loop
            next_screen="$(cat /tmp/wifi-next-screen)"
            if [ "$next_screen" = "exit" ]; then
                break
            fi
        elif echo "$selection" | grep -q "^Forget a network$"; then
            forget_network_loop
            next_screen="$(cat /tmp/wifi-next-screen)"
            if [ "$next_screen" = "exit" ]; then
                break
            fi
        elif echo "$selection" | grep -q "^Refresh connection$"; then
            show_message "Disconnecting from Wi-Fi" forever
            if ! wifi_off; then
                show_message "Failed to stop Wi-Fi" 2
                continue
            fi

            show_message "Refreshing connection" forever
            if ! wifi_on; then
                show_message "Failed to enable Wi-Fi" 2
                continue
            fi
        fi
    done
}

main "$@"

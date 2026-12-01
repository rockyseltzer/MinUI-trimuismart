#!/bin/sh
# MinUI.pak: started by the root filesystem's init (/etc/init.d/minui-run)
# once the initrd has mounted the card. Nothing from the stock firmware runs.

#######################################

export PLATFORM="trimuismart"
export SDCARD_PATH="/mnt/SDCARD"
export BIOS_PATH="$SDCARD_PATH/Bios"
export SAVES_PATH="$SDCARD_PATH/Saves"
export SYSTEM_PATH="$SDCARD_PATH/.system/$PLATFORM"
export CORES_PATH="$SYSTEM_PATH/cores"
export USERDATA_PATH="$SDCARD_PATH/.userdata/$PLATFORM"
export SHARED_USERDATA_PATH="$SDCARD_PATH/.userdata/shared"
export LOGS_PATH="$USERDATA_PATH/logs"
export DATETIME_PATH="$SHARED_USERDATA_PATH/datetime.txt"

export SDL_AUDIO_ALSA_SET_BUFFER_SIZE=1

mkdir -p "$USERDATA_PATH"
mkdir -p "$LOGS_PATH"
mkdir -p "$SHARED_USERDATA_PATH/.minui"

echo A,B,X,Y,L,R > /sys/module/gpio_keys_polled/parameters/button_config

CPU_DIR=/sys/devices/system/cpu/cpu0/cpufreq
cpu_fixed() {
	echo userspace > $CPU_DIR/scaling_governor
	echo 60000 > $CPU_DIR/scaling_min_freq
	echo "$1" > "$CPU_DIR/scaling_max_freq"
	echo "$1" > "$CPU_DIR/scaling_min_freq"
	echo "$1" > "$CPU_DIR/scaling_setspeed"
}
CPU_SPEED_PERF=1536000
cpu_fixed $CPU_SPEED_PERF

export LD_LIBRARY_PATH=$SYSTEM_PATH/lib:/usr/trimui/lib:$LD_LIBRARY_PATH
export PATH=$SYSTEM_PATH/bin:$PATH

leds_off

keymon.elf &

if [ -f "$DATETIME_PATH" ]; then
	DATETIME=$(cat "$DATETIME_PATH")
	date +'%F %T' -s "$DATETIME"
	DATETIME=$(date +'%s')
	date -u -s "@$DATETIME"
fi

AUTO_PATH=$USERDATA_PATH/auto.sh
BTSTACK_PATH=$SDCARD_PATH/Tools/$PLATFORM/Bluetooth.pak/btstack
if [ -f "$USERDATA_PATH/Bluetooth/start-on-boot" ] && [ -f "$BTSTACK_PATH/start-stack.sh" ]; then
	sh "$BTSTACK_PATH/start-stack.sh" &
fi

if [ -f "$AUTO_PATH" ]; then
	"$AUTO_PATH"
fi

cd "$(dirname "$0")" || exit 1

EXEC_PATH="/tmp/minui_exec"
NEXT_PATH="/tmp/next"
touch "$EXEC_PATH"  && sync
while [ -f $EXEC_PATH ]; do
	minui.elf > $LOGS_PATH/minui.txt 2>&1
	cpu_fixed $CPU_SPEED_PERF
	date +'%F %T' > "$DATETIME_PATH"
	sync

	if [ -f $NEXT_PATH ]; then
		CMD=$(cat "$NEXT_PATH")
		eval "$CMD"
		rm -f $NEXT_PATH
		cpu_fixed $CPU_SPEED_PERF
		date +'%F %T' > "$DATETIME_PATH"
		sync
	fi

	if [ -f "/tmp/poweroff" ]; then
		rm -f "/tmp/poweroff"
		killall keymon.elf
		shutdown
		/etc/init.d/minui-stop
		cpu_fixed 60000
		LED_ON=true
		while :; do
			if $LED_ON; then
				LED_ON=false
				leds_off
			else
				LED_ON=true
				leds_on
			fi
			sleep 0.5
		done
	fi
done

poweroff

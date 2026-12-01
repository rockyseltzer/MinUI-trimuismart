#!/bin/sh
# Build MinUI's root filesystem: the stock TRIMUI Smart rootfs, cut down to
# what MinUI uses, plus MinUI's own start-up (rootfs/ next to this script),
# as a squashfs file the initrd mounts from the card.
#
# usage: make_rootfs.sh <stock rootfs dir> <out.sqfs> [dev]
#   the dir: rootfs.fex unpacked with unpack_stock.sh
#   dev: a development build, with adb (published builds have none)
# Needs mksquashfs (squashfs-tools); no root.
set -e
STOCK=$1
OUT=$2
DEV=$3
HERE=$(cd "$(dirname "$0")" && pwd)
if ! { [ -x "$STOCK/bin/busybox" ] && [ -n "$OUT" ]; }; then
	echo "usage: $0 <stock rootfs dir> <out.sqfs> [dev]" >&2
	exit 1
fi
STOCK=$(cd "$STOCK" && pwd)
mkdir -p "$(dirname "$OUT")"
OUT=$(cd "$(dirname "$OUT")" && pwd)/$(basename "$OUT")

T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
R=$T/root
cp -a "$STOCK" "$R"

cd "$R"
rm -rf lost+found
rm -rf usr/trimui/apps usr/trimui/bin usr/trimui/res
rm -rf pseudo_init rdinit etc/rc.d etc/main
rm -rf www stress spec base usr/lib/tt-data
rm -f usr/bin/gdb usr/bin/gdbserver usr/bin/tinatest usr/bin/tt usr/bin/updateui \
	usr/bin/stress-ng usr/bin/iozone usr/sbin/hostapd
rm -f lib/firmware/*xr829*
find lib/modules/3.4.39 -type f ! -name gpio_keys_polled.ko -delete

cp -a "$HERE/rootfs/." "$R/"
chmod 755 etc/init.d/minui-boot etc/init.d/minui-run etc/init.d/minui-stop
mkdir -p rom overlay mnt/SDCARD

sed '/^pcm.PlaybackDmix/,/^}/s/period_size 1024/period_size 512/' etc/asound.conf >etc/asound.conf.speaker
grep -q 'period_size 512' etc/asound.conf.speaker || { echo "asound.conf: no dmix period to change" >&2; exit 1; }
cp etc/asound.conf.speaker etc/asound.conf

if [ "$DEV" = dev ]; then
	# shellcheck disable=SC2016
printf '#!/bin/sh\nif [ "$1" = "-c" ]; then exec /bin/sh -c "$2"; else exec /bin/sh; fi\n' >bin/adb_shell
	chmod 755 bin/adb_shell
else
	rm -f bin/adbd bin/adb_shell etc/init.d/adbd etc/adb_profile usr/lib/opkg/info/adb.*
fi

cd /
mksquashfs "$R" "$OUT" -comp xz -all-root -noappend -quiet -no-progress
echo "rootfs: $(du -k "$OUT" | cut -f1) KiB -> $OUT${DEV:+ (dev)}"

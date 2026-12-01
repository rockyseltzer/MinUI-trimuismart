#!/bin/sh
# Unpack the stock rootfs image (rootfs.fex, ext4) for make_rootfs.sh and
# make_initrd.py. debugfs keeps the symlinks as they are on the device. It
# warns that it can't chown; the images make everything root's, as on the
# device. No root needed.
# usage: unpack_stock.sh <rootfs.fex> <out dir>
set -e
if ! { [ -f "$1" ] && [ -n "$2" ]; }; then
	echo "usage: $0 <rootfs.fex> <out dir>" >&2
	exit 1
fi
PATH=$PATH:/sbin:/usr/sbin
rm -rf "$2"
mkdir -p "$2"
debugfs -R "rdump / $2" "$1" 2>/dev/null
if ! { [ -x "$2/bin/busybox" ] && [ -f "$2/lib/modules/3.4.39/gpio_keys_polled.ko" ]; }; then
	echo "unpack failed" >&2
	exit 1
fi

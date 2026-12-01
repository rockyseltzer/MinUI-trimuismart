#!/usr/bin/env python3
"""Build MinUI's initrd as a U-Boot legacy ramdisk image (uncompressed newc cpio).

Contents: init (next to this script), the stock busybox with its applet links and
the glibc pieces it needs, taken from the unpacked stock rootfs, and MinUI's
Info-ZIP unzip (which applies MinUI.zip and MinUI-update.zip), dosfstools'
fsck.fat (which checks the card after an unclean power-off), the buttons'
kernel module (for B in USB storage mode), and the screens init shows
(screens/*.png, made with minui-presenter on the device so they look like
MinUI), as gzipped framebuffer data. Development builds add
stock adbd and /bin/adb_shell. Everything is owned by root. Needs Pillow.
Based on the SD boot test initrd (tested on the device, 2026-11-17).

usage: make_initrd.py <stock rootfs dir> <unzip> <fsck.fat> <out uInitrd> [dev]
"""
import gzip
import os
import struct
import sys
import time
import zlib

if len(sys.argv) < 5:
    sys.exit(__doc__)
R, UNZIP, FSCK, OUT = sys.argv[1:5]
DEV = len(sys.argv) > 5 and sys.argv[5] == 'dev'
HERE = os.path.dirname(os.path.abspath(__file__))
LIBS = ['ld-2.23.so', 'ld-linux-armhf.so.3', 'libc-2.23.so', 'libc.so.6', 'libm-2.23.so', 'libm.so.6',
        'libpthread-2.23.so', 'libpthread.so.0', 'libcrypt-2.23.so', 'libcrypt.so.1',
        'libresolv-2.23.so', 'libresolv.so.2', 'libgcc_s.so.1']

entries = []

def d(p):
    entries.append((p, 0o040755, b'', 0))

def f(p, data, mode=0o100755):
    entries.append((p, mode, data, 0))

def l(p, target):
    entries.append((p, 0o120777, target.encode(), 0))

def c(p, major, minor):
    entries.append((p, 0o020600, b'', (major, minor)))

def read(p):
    with open(p, 'rb') as fh:
        return fh.read()

for x in ['bin', 'sbin', 'lib', 'dev', 'proc', 'sys', 'tmp', 'etc', 'root', 'screens']:
    d(x)
c('dev/console', 5, 1)
c('dev/null', 1, 3)
f('init', read(os.path.join(HERE, 'init')))
f('bin/busybox', read(os.path.join(R, 'bin/busybox')))
f('bin/unzip', read(UNZIP))
f('bin/fsck.fat', read(FSCK))
if DEV:
    f('bin/adbd', read(os.path.join(R, 'bin/adbd')))
    f('bin/adb_shell', b'#!/bin/sh\nif [ "$1" = "-c" ]; then exec /bin/sh -c "$2"; else exec /bin/sh; fi\n')
applets = set()
for root, dirs, files in os.walk(R):
    for n in files:
        p = os.path.join(root, n)
        if os.path.islink(p) and os.readlink(p).endswith('busybox'):
            applets.add(n)
for a in sorted(applets):
    if a not in ('busybox', 'unzip', 'fsck.fat', 'adbd', 'adb_shell'):
        l('bin/' + a, 'busybox')
for n in LIBS:
    p = os.path.join(R, 'lib', n)
    if os.path.islink(p):
        l('lib/' + n, os.readlink(p))
    else:
        f('lib/' + n, read(p))
f('lib/gpio_keys_polled.ko', read(os.path.join(R, 'lib/modules/3.4.39/gpio_keys_polled.ko')), 0o100644)

def fb(png):
    """A 320x240 screen as /dev/fb0 data: the panel is 240x320 portrait, RGB565
    (MinUI's own layer has the same layout), so turn it a quarter clockwise."""
    from PIL import Image
    im = Image.open(png).convert('RGB')
    assert im.size == (320, 240), png
    im = im.rotate(90, expand=True)
    px = im.tobytes()
    out = bytearray()
    for i in range(0, len(px), 3):
        r, g, b = px[i], px[i + 1], px[i + 2]
        out += struct.pack('<H', ((b >> 3) << 11) | ((g >> 2) << 5) | (r >> 3))
    return bytes(out)

SCREENS = os.path.join(HERE, 'screens')
for n in sorted(os.listdir(SCREENS)):
    if n.endswith('.png'):
        f('screens/' + n[:-4] + '.gz', gzip.compress(fb(os.path.join(SCREENS, n)), 9, mtime=0), 0o100644)
f('etc/passwd', b'root:x:0:0:root:/root:/bin/sh\n', 0o100644)

def newc(ino, name, mode, data, rdev):
    nb = name.encode() + b'\0'
    maj, mnr = rdev if rdev else (0, 0)
    h = '070701' + ''.join('%08X' % v for v in
                           (ino, mode, 0, 0, 1, 0, len(data), 0, 0, maj, mnr, len(nb), 0))
    out = h.encode() + nb
    out += b'\0' * (-len(out) % 4) + data
    return out + b'\0' * (-len(out) % 4)

cpio = b''.join(newc(i + 1, p, m, data, rd) for i, (p, m, data, rd) in enumerate(entries))
cpio += newc(0, 'TRAILER!!!', 0, b'', 0)
cpio += b'\0' * (-len(cpio) % 512)

name = (b'MinUI initrd' + (b' (dev)' if DEV else b'')).ljust(32, b'\0')
hdr = struct.pack('>IIIIIIIBBBB32s', 0x27051956, 0, int(time.time()), len(cpio), 0, 0,
                  zlib.crc32(cpio) & 0xffffffff, 5, 2, 3, 0, name)
hdr = hdr[:4] + struct.pack('>I', zlib.crc32(hdr) & 0xffffffff) + hdr[8:]
with open(OUT, 'wb') as fh:
    fh.write(hdr + cpio)
print('initrd: %d entries, cpio %d bytes -> %s%s' % (len(entries), len(cpio), OUT, ' (dev)' if DEV else ''))

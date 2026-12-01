# cores (trimuismart): the cores in the build, each pinned to a commit, with
# their repos and build flags for the Cortex-A7.

CORES = fceumm gambatte gpsp picodrive snes9x2005_plus
CORES+= mednafen_pce_fast pokemini race
CORES+= fbalpha2012_neogeo fbalpha2012_cps1 fbalpha2012_cps2
CORES+= quicknes snes9x2002
CORES+= handy mednafen_wswan prosystem gw fake-08

fbalpha2012_cps1_HASH = 5542c1848ef8
fbalpha2012_cps2_HASH = e3f3ae46f120
fbalpha2012_neogeo_HASH = e092097037d4
fceumm_HASH = e0f3086a8104
gambatte_HASH = 77f2567d718b
gpsp_HASH = 5819380c2ffb
mednafen_pce_fast_HASH = 2de1ce1c3f23
picodrive_HASH = 9f46ee4e9680
pokemini_HASH = 132111b76343
race_HASH = c7810dd7f172
snes9x2005_plus_HASH = a79dfe9047e7
quicknes_HASH = 26bb785c9ded
snes9x2002_HASH = 6ffbf9ef4f00
handy_HASH = bc55d462f0b2
mednafen_wswan_HASH = 4b01295838ea
prosystem_HASH = 8a88014287c7
gw_HASH = 91d599b951e7
fake-08_HASH = 814991a2571a

mednafen_pce_fast_REPO = https://github.com/libretro/beetle-pce-fast-libretro

handy_REPO = https://github.com/libretro/libretro-handy
mednafen_wswan_REPO = https://github.com/libretro/beetle-wswan-libretro
prosystem_REPO = https://github.com/libretro/prosystem-libretro
gw_REPO = https://github.com/libretro/gw-libretro
gw_MAKEFILE = Makefile.libretro

fake-08_REPO = https://github.com/jtothebell/fake-08
fake-08_FLAGS = CROSS_COMPILE=$(CXX17_CROSS_COMPILE) CC="$(CXX17_CROSS_COMPILE)gcc --sysroot=$(PREFIX)/.." CXX="$(CXX17_CROSS_COMPILE)g++ --sysroot=$(PREFIX)/.." LDFLAGS="-lm -static-libstdc++ -static-libgcc"
fake-08_CORE = fake08_libretro.so
fake-08_BUILD_PATH = fake-08/platform/libretro

fceumm_REPO = https://github.com/libretro/libretro-fceumm

gambatte_REPO = https://github.com/libretro/gambatte-libretro

picodrive_REPO = https://github.com/irixxxx/picodrive
picodrive_MAKEFILE = Makefile.libretro

pokemini_REPO = https://github.com/libretro/PokeMini
pokemini_MAKEFILE = Makefile.libretro

snes9x2005_plus_REPO = https://github.com/libretro/snes9x2005

quicknes_REPO = https://github.com/libretro/QuickNES_Core
snes9x2005_plus_FLAGS = USE_BLARGG_APU=1

fbalpha2012_neogeo_REPO = https://github.com/libretro/fbalpha2012_neogeo
fbalpha2012_cps1_REPO = https://github.com/libretro/fbalpha2012_cps1
fbalpha2012_cps1_MAKEFILE = makefile.libretro
fbalpha2012_cps2_REPO = https://github.com/libretro/fbalpha2012_cps2
fbalpha2012_cps2_MAKEFILE = makefile.libretro
fbalpha2012_neogeo_FLAGS = platform=unix CC=$(CROSS_COMPILE)gcc CXX=$(CROSS_COMPILE)g++ AR=$(CROSS_COMPILE)ar
fbalpha2012_cps1_FLAGS = platform=unix CC=$(CROSS_COMPILE)gcc CXX=$(CROSS_COMPILE)g++ AR=$(CROSS_COMPILE)ar
fbalpha2012_cps2_FLAGS = platform=unix CC=$(CROSS_COMPILE)gcc CXX=$(CROSS_COMPILE)g++ AR=$(CROSS_COMPILE)ar

UNIX_CROSS = platform=unix CC=$(CROSS_COMPILE)gcc CXX=$(CROSS_COMPILE)g++ AR=$(CROSS_COMPILE)ar
handy_FLAGS = $(UNIX_CROSS)
mednafen_wswan_FLAGS = $(UNIX_CROSS)
prosystem_FLAGS = $(UNIX_CROSS)
gw_FLAGS = $(UNIX_CROSS)

include ../../all/cores/makefile

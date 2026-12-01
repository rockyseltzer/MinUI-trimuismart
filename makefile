# MinUI-trimuismart: custom MinUI firmware for the TRIMUI Smart.
# Builds natively on Linux (no Docker).
#
#   make            build everything and package releases/MinUI-trimuismart-*.zip
#   make DEV=1      a development build (adb over USB), named *-dev-*
#   make build      compile only
#   make shell      shell with the cross-compile environment set
#   make toolchain  one-time toolchain setup
#   make lint       cppcheck on the C code, ShellCheck on the scripts; fails
#                   on any finding (LINT_STRICT=0: only on cppcheck errors)
#                   (workspace/lint.sh; set CPPCHECK=... for Cppcheck Premium)

override PLATFORM := trimuismart

BUILD_HASH:=$(shell git rev-parse --short HEAD)
RELEASE_TIME:=$(shell TZ=GMT date +%Y%m%d)
RELEASE_BETA=$(if $(DEV),-dev)
RELEASE_BASE=MinUI-trimuismart-$(RELEASE_TIME)$(RELEASE_BETA)
RELEASE_DOT:=$(shell find ./releases/. -regextype posix-extended -regex ".*/${RELEASE_BASE}-[0-9]+\.zip" 2>/dev/null | wc -l | sed 's/ //g')
RELEASE_NAME=$(RELEASE_BASE)-$(RELEASE_DOT)

.PHONY: build lint

export MAKEFLAGS=--no-print-directory

STOCK_FW ?= $(HOME)/trimui/vendor-fw/fw

all: setup build system cores strip boot package

lint:
	PLATFORM=$(PLATFORM) sh ./workspace/lint.sh

shell:
	make -f makefile.toolchain PLATFORM=$(PLATFORM)

toolchain:
	make toolchain -f makefile.toolchain PLATFORM=$(PLATFORM)

name: 
	@echo $(RELEASE_NAME)

build:
	make build -f makefile.toolchain PLATFORM=$(PLATFORM)

system:
	make -f ./workspace/$(PLATFORM)/platform/makefile.copy PLATFORM=$(PLATFORM)
	
	cp ./workspace/$(PLATFORM)/keymon/keymon.elf ./build/SYSTEM/$(PLATFORM)/bin/
	cp ./workspace/$(PLATFORM)/libmsettings/libmsettings.so ./build/SYSTEM/$(PLATFORM)/lib
	cp ./workspace/all/minui/build/$(PLATFORM)/minui.elf ./build/SYSTEM/$(PLATFORM)/bin/
	cp ./workspace/all/minarch/build/$(PLATFORM)/minarch.elf ./build/SYSTEM/$(PLATFORM)/bin/
	cp ./workspace/all/syncsettings/build/$(PLATFORM)/syncsettings.elf ./build/SYSTEM/$(PLATFORM)/bin/
	cp ./workspace/all/say/build/$(PLATFORM)/say.elf ./build/SYSTEM/$(PLATFORM)/bin/
	cp ./workspace/all/clock/build/$(PLATFORM)/clock.elf ./build/CARD/Tools/$(PLATFORM)/Clock.pak/
	cp ./workspace/all/minput/build/$(PLATFORM)/minput.elf ./build/CARD/Tools/$(PLATFORM)/Input.pak/
	cp ./workspace/all/battery/build/$(PLATFORM)/battery.elf ./build/CARD/Tools/$(PLATFORM)/Battery.pak/
	cp ./workspace/all/info/build/$(PLATFORM)/info.elf ./build/CARD/Tools/$(PLATFORM)/Hardware.pak/

cores:
	cp ./workspace/$(PLATFORM)/cores/output/fceumm_libretro.so ./build/SYSTEM/$(PLATFORM)/cores
	cp ./workspace/$(PLATFORM)/cores/output/gambatte_libretro.so ./build/SYSTEM/$(PLATFORM)/cores
	cp ./workspace/$(PLATFORM)/cores/output/gpsp_libretro.so ./build/SYSTEM/$(PLATFORM)/cores
	cp ./workspace/$(PLATFORM)/cores/output/picodrive_libretro.so ./build/SYSTEM/$(PLATFORM)/cores
	cp ./workspace/$(PLATFORM)/cores/output/snes9x2005_plus_libretro.so ./build/SYSTEM/$(PLATFORM)/cores
	
	cp ./workspace/$(PLATFORM)/cores/output/pokemini_libretro.so ./build/CARD/Emus/$(PLATFORM)/PKM.pak
	cp ./workspace/$(PLATFORM)/cores/output/fbalpha2012_neogeo_libretro.so ./build/CARD/Emus/$(PLATFORM)/NEOGEO.pak
	cp ./workspace/$(PLATFORM)/cores/output/fbalpha2012_cps1_libretro.so ./build/CARD/Emus/$(PLATFORM)/CPS1.pak
	cp ./workspace/$(PLATFORM)/cores/output/fbalpha2012_cps2_libretro.so ./build/CARD/Emus/$(PLATFORM)/CPS2.pak
	cp ./workspace/$(PLATFORM)/cores/output/mednafen_pce_fast_libretro.so ./build/CARD/Emus/$(PLATFORM)/PCE.pak
	cp ./workspace/$(PLATFORM)/cores/output/mednafen_pce_fast_libretro.so ./build/CARD/Emus/$(PLATFORM)/PCECD.pak
	cp ./workspace/$(PLATFORM)/cores/output/race_libretro.so ./build/CARD/Emus/$(PLATFORM)/NGP.pak
	cp ./workspace/$(PLATFORM)/cores/output/race_libretro.so ./build/CARD/Emus/$(PLATFORM)/NGPC.pak
	cp ./workspace/$(PLATFORM)/cores/output/quicknes_libretro.so ./build/CARD/Emus/$(PLATFORM)/QNES.pak
	cp ./workspace/$(PLATFORM)/cores/output/snes9x2002_libretro.so ./build/CARD/Emus/$(PLATFORM)/SFC02.pak
	cp ./workspace/$(PLATFORM)/cores/output/handy_libretro.so ./build/CARD/Emus/$(PLATFORM)/LYNX.pak
	cp ./workspace/$(PLATFORM)/cores/output/mednafen_wswan_libretro.so ./build/CARD/Emus/$(PLATFORM)/WS.pak
	cp ./workspace/$(PLATFORM)/cores/output/mednafen_wswan_libretro.so ./build/CARD/Emus/$(PLATFORM)/WSC.pak
	cp ./workspace/$(PLATFORM)/cores/output/prosystem_libretro.so ./build/CARD/Emus/$(PLATFORM)/A7800.pak
	cp ./workspace/$(PLATFORM)/cores/output/gw_libretro.so ./build/CARD/Emus/$(PLATFORM)/GW.pak
	cp ./workspace/$(PLATFORM)/cores/output/fake08_libretro.so ./build/CARD/Emus/$(PLATFORM)/P8.pak
	
clean:
	rm -rf ./build

setup: name
	rm -rf ./build
	mkdir -p ./releases
	cp -R ./skeleton ./build
	
	cd ./build && find . -type f -name '.keep' -delete
	cd ./build && find . -type f -name '*.meta' -delete
	echo $(BUILD_HASH) > ./workspace/hash.txt
	
	mkdir -p ./workspace/readmes
	cp ./skeleton/README.txt ./workspace/readmes/README-in.txt
	
STRIP ?= $(CURDIR)/toolchains/$(PLATFORM)-toolchain/usr/bin/arm-buildroot-linux-gnueabihf-strip
strip:
	find ./build/SYSTEM/$(PLATFORM) ./build/CARD -type f \( -name '*.elf' -o -name '*_libretro.so' -o -name 'libmsettings.so' \) -exec "$(STRIP)" --strip-unneeded {} +

BOOT_DIR = ./build/SYSTEM/$(PLATFORM)/boot
boot:
	./workspace/$(PLATFORM)/boot/unpack_stock.sh $(STOCK_FW)/parts/rootfs.fex ./build/STOCK
	mkdir -p $(BOOT_DIR)
	cp $(STOCK_FW)/boot/uImage $(BOOT_DIR)/
	./workspace/$(PLATFORM)/boot/make_rootfs.sh ./build/STOCK $(BOOT_DIR)/rootfs.sqfs $(if $(DEV),dev)
	python3 ./workspace/$(PLATFORM)/boot/make_initrd.py ./build/STOCK ./workspace/$(PLATFORM)/other/unzip60/unzip ./workspace/$(PLATFORM)/other/dosfstools/fsck.fat $(BOOT_DIR)/uInitrd $(if $(DEV),dev)
	rm -rf ./build/STOCK

package:
	mkdir -p ./build/PACKAGE
	cp ./workspace/readmes/README-out.txt ./build/PACKAGE/README.txt
	rm -rf ./workspace/readmes

	printf '%s\n%s\n' "$(RELEASE_NAME)" "$(BUILD_HASH)" > ./build/SYSTEM/version.txt
	mkdir -p ./build/PAYLOAD/.system
	cp -R ./build/SYSTEM/trimuismart ./build/SYSTEM/res ./build/SYSTEM/version.txt ./build/PAYLOAD/.system/
	cd ./build/PAYLOAD && zip -qr ../PACKAGE/MinUI.zip .system

	cp -R ./build/CARD/Bios ./build/CARD/Roms ./build/CARD/Saves ./build/CARD/Emus ./build/CARD/Tools ./build/PACKAGE/

	cd ./build && find . -type f -name '.DS_Store' -delete
	cd ./build/PACKAGE && zip -qr ../../releases/$(RELEASE_NAME).zip MinUI.zip Bios Roms Saves Emus Tools README.txt
	echo "$(RELEASE_NAME)" > ./build/latest.txt
	@echo "packaged releases/$(RELEASE_NAME).zip"

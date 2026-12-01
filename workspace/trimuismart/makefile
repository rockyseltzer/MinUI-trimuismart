# trimuismart: builds the helpers the card uses: DinguxCommander (Files),
# unzip and fsck.fat (for the initrd).

ifeq (,$(PLATFORM))
PLATFORM=$(UNION_PLATFORM)
endif

ifeq (,$(PLATFORM))
$(error please specify PLATFORM, for example, PLATFORM=trimuismart make)
endif

REQUIRES_COMMANDER=other/DinguxCommander
REQUIRES_UNZIP60=other/unzip60
REQUIRES_DOSFSTOOLS=other/dosfstools

all: readmes

early: $(REQUIRES_COMMANDER) $(REQUIRES_UNZIP60) $(REQUIRES_DOSFSTOOLS)
	mkdir -p other
	cd other/DinguxCommander && make -j
	cd other/unzip60 && make -f unix/Makefile.trimuismart unzip
	cd other/dosfstools/src && sed -e 's/@PACKAGE_VERSION@/4.2/' -e 's/@RELEASE_DATE@/2021-01-31/' -e 's/@configure_input@//' version.h.in > version.h && \
		$(CROSS_COMPILE)gcc -Os -D_FILE_OFFSET_BITS=64 -D_GNU_SOURCE -DHAVE_ENDIAN_H -DHAVE_VASPRINTF -include version.h -I. \
		check.c file.c fsck.fat.c lfn.c boot.c common.c fat.c io.c charconv.c -o ../fsck.fat && \
		$(CROSS_COMPILE)strip ../fsck.fat

clean:
	cd other/DinguxCommander && make clean
	cd other/unzip60 && make -f unix/Makefile.trimuismart clean
	rm -f other/dosfstools/fsck.fat other/dosfstools/src/version.h

$(REQUIRES_COMMANDER):
	git clone --depth 1 --branch trimui-smart https://github.com/shauninman/DinguxCommander.git $(REQUIRES_COMMANDER)
$(REQUIRES_UNZIP60):
	git clone --depth 1 https://github.com/shauninman/unzip60.git $(REQUIRES_UNZIP60)
$(REQUIRES_DOSFSTOOLS):
	git clone --depth 1 --branch v4.2 https://github.com/dosfstools/dosfstools.git $(REQUIRES_DOSFSTOOLS)

include ../all/readmes/makefile

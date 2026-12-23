# Compilación para el Snowsky Disc. Se ejecuta DENTRO del contenedor disc-build (ver build.sh),
# con el SDK de FiiO en /sdk y este proyecto en /work.
SDK         ?= /sdk
VERSION     ?= dev
TP          := $(SDK)/third_party
CC          := $(SDK)/toolchain/bin/mips-linux-gnu-gcc
LVGL        := $(TP)/lvgl
CPPFLAGS    := -I$(LVGL)/include -I$(LVGL)/include/lvgl -I$(LVGL)/include/lvgl/src \
               -I$(TP)/freetype/include/freetype2 -I$(TP)/lv_drivers -I$(TP)/lv_drivers/display \
               -I$(TP)/lv_drivers/indev -I$(SDK)/include -I../src \
               -I$(TP)/tinyalsa/include/tinyalsa -I$(TP)/fiio_decoder/include \
               -D_GNU_SOURCE -DLV_CONF_INCLUDE_SIMPLE -DLV_LVGL_H_INCLUDE_SIMPLE \
               -DMAKE_SCREEN_RESOLUTION=2 -DMAKE_FBIO_WAITFORVSYNC -DLV_MAKE_BY_MIPS \
               -DAPP_VERSION='"$(VERSION)"'
CFLAGS      := -O2 -Wall -Wno-unused-parameter -pthread
LDFLAGS     := -no-pie -Wl,--dynamic-linker=/lib/ld-linux-mipsn8.so.1 -Wl,-rpath,'$$ORIGIN'
LDLIBS      := $(LVGL)/lib/liblvgl.a $(TP)/freetype/lib/libfreetype.a $(SDK)/lib/libdisc_hw.so.1 \
               $(TP)/tinyalsa/lib/libtinyalsa.so -pthread -lm -ldl

APP_SRC     := $(wildcard ../src/*.c) main_disc.c player_disc.c bt_disc.c unplug_disc.c hw_disc.c avrcp_disc.c eq_disc.c
OBJ         := $(patsubst %.c,build/%.o,$(notdir $(APP_SRC))) build/fbdev.o build/evdev.o
PKG         := build/tfcard/apps/disc_albums

vpath %.c ../src . $(TP)/lv_drivers/display $(TP)/lv_drivers/indev

all: build/disc_albums

build/disc_albums: $(OBJ)
	$(CC) $(LDFLAGS) $^ $(LDLIBS) -o $@

build/%.o: %.c ../src/app.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

build:
	mkdir -p build

package: build/disc_albums app.json icon.png bt.sh
	rm -rf $(PKG) && mkdir -p $(PKG)
	install -m 0755 build/disc_albums $(PKG)/disc_albums
	install -m 0755 $(SDK)/lib/libdisc_hw.so.1 $(PKG)/libdisc_hw.so.1
	install -m 0644 app.json $(PKG)/app.json
	install -m 0644 icon.png $(PKG)/icon.png
	install -m 0755 bt.sh $(PKG)/bt.sh

clean:
	rm -rf build

.PHONY: all package clean

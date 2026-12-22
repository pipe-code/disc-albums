# Simulador en Mac: compila LVGL 8.4 (la del SDK de FiiO, con su lv_conf.h) + la app + SDL2.
LVGL    := ../sdk/third_party/lvgl/source
CC      := clang
CFLAGS  := -O2 -g -DLV_CONF_INCLUDE_SIMPLE -I$(LVGL) -I$(LVGL)/src -I../src \
           $(shell pkg-config --cflags freetype2 sdl2) -Wno-everything
LDLIBS  := $(shell pkg-config --libs freetype2 sdl2) -lm -lpthread

LV_SRC  := $(shell find $(LVGL)/src -name '*.c')
LV_OBJ  := $(patsubst $(LVGL)/src/%.c,build/lvgl/%.o,$(LV_SRC))
APP_SRC := $(wildcard ../src/*.c) sim_main.c player_sim.c bt_sim.c hw_sim.c
APP_OBJ := $(patsubst %.c,build/app/%.o,$(notdir $(APP_SRC)))

disc_albums: $(LV_OBJ) $(APP_OBJ)
	$(CC) -o $@ $^ $(LDLIBS)

build/lvgl/%.o: $(LVGL)/src/%.c
	@mkdir -p $(dir $@)
	@$(CC) $(CFLAGS) -c $< -o $@

build/app/%.o: ../src/%.c ../src/app.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Wall -Wno-unused-parameter -c $< -o $@

build/app/player_sim.o: player_sim.c ../src/app.h ../src/player.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Wall -c $< -o $@

build/app/bt_sim.o: bt_sim.c ../src/bt.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Wall -c $< -o $@

build/app/hw_sim.o: hw_sim.c ../src/hw.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Wall -c $< -o $@

build/app/sim_main.o: sim_main.c ../src/app.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -Wall -c $< -o $@

run: disc_albums
	./disc_albums data

clean:
	rm -rf build disc_albums

.PHONY: run clean

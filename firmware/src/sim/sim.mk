# The screen simulator (docs/SIMULATOR.md): the radio's UI code, LVGL and
# the fonts, built with the PC's gcc, on stand-ins for the radio.
#
#   make -C src sim             build/sim/shackbox-sim
#   make -C src sim SDL=0       without the window, even if SDL2 is there
#   make -C src sim SAN=1       with AddressSanitizer and UBSan, into
#                               build/sim-san/ (tools/test_sim_all_pages.py)
#
# The window needs SDL2 (zlib licence; apt install libsdl2-dev); without it
# the simulator runs scripts and writes PNGs only.

HOSTCC  ?= gcc
SAN     ?= 0
SIM_OUT := $(if $(filter 1,$(SAN)),build/sim-san,build/sim)
SIM_BIN := $(SIM_OUT)/shackbox-sim
LVGL    ?= third_party/lvgl

SDL ?= $(if $(shell command -v sdl2-config 2>/dev/null),1,0)

# the app's files, but main.c (sim/sim_main.c has its loop) and what the
# simulator stands in for (sim/stubs.c, sim/feeds.c)
SIM_NOT := app/main.c
# the library's ARDOP memory, by the firmware's linker script (sim/fake_modes.c
# clears nothing)
SIM_NOT += app/ardop_mem.c
# the online update's radio side (app/update.c and friends, the Wi-Fi
# transport and its task): no card or Wi-Fi to run them on here;
# sim/fake_update.c stands in for upd_run.h (idle, nothing offered), and
# SET > Online Update's page (upd_ui.c, upd_view.c) is the real one
SIM_NOT += app/update.c app/upd_sweep.c app/update_cmd.c app/upd_run.c app/upd_net.c
# FreeDV (VA3BPF's, on codec2 fetched into third_party/codec2 and built for
# the radio only): sim/fake_fdv.c stands in
SIM_NOT += modes/fdv.c modes/fdv_port.c modes/fdv_neon.c
# JS8's receiver, sender and page: APPS\JS8.BIN's (src/Makefile JS8_SRC), not
# APP.BIN's; APP.BIN has only its tile (app/js8_go.c), which starts the app
SIM_NOT += app/js8_rx.c app/js8_tx.c app/js8_ui.c
SIM_SRC := $(filter-out $(SIM_NOT),$(wildcard app/*.c)) \
           $(wildcard ui/*.c ui/fonts/*.c) gui/lv_port.c gui/tiles.c \
           lib/lib.c lib/json.c lib/app_image.c lib/handover.c fs/fat.c fs/sd_paths.c tests/host/host.c tests/host/psk_gen.c \
           $(filter-out $(SIM_NOT),$(wildcard modes/*.c vocoder/*.c)) rtos/settings.c remote/card.c \
           drivers/keys.c drivers/dials.c drivers/bt_frames.c drivers/passband.c drivers/filpreset.c drivers/tx_guard.c drivers/ssb_rx.c drivers/rx_dsp.c drivers/cw_key.c drivers/flash_wait.c drivers/duplex.c drivers/txfreq.c drivers/tone_sql.c drivers/vox.c \
           apps/hamclock/hc_ui.c apps/hamclock/hc_stations.c apps/hamclock/hc_clock.c \
           $(wildcard sim/*.c)
LVGL_SRC := $(shell find $(LVGL)/src -name '*.c' 2>/dev/null)

SIM_INC := -Isim/include -Isim -Iapp -Iapps/hamclock -Itests/host -Iinclude -Ilib -Idrivers -Ifs -Iremote -Irtos \
           -Igui -Iui -I$(LVGL) -Iwifi -Imodes -Ivocoder -DLV_CONF_INCLUDE_SIMPLE
# as the host tests (src/Makefile, test): no format checks, as uint32_t is
# unsigned long on ARM (%lu) and unsigned int here
SIM_CFLAGS := -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-format -fno-builtin \
              -fno-tree-loop-distribute-patterns -MMD -MP \
              -include sim/include/sim_pre.h $(SIM_INC) -DSIM=1
SIM_LIBS := -lm
# SAN=1: AddressSanitizer and UBSan, for the all-pages test
# (tools/test_sim_all_pages.py): each memory error or undefined behaviour
# is reported on stderr; UBSan goes on after it, ASan too with
# ASAN_OPTIONS=halt_on_error=0 (the test's), so one run lists them all.
# LVGL as it is, without them
ifeq ($(SAN),1)
SAN_FLAGS  := -fsanitize=address,undefined -fsanitize-recover=address -fno-omit-frame-pointer
SIM_CFLAGS += $(SAN_FLAGS)
SIM_LIBS   += $(SAN_FLAGS)
endif
ifeq ($(SDL),1)
SIM_CFLAGS += -DSIM_SDL=1 $(shell sdl2-config --cflags)
SIM_LIBS   += $(shell sdl2-config --libs)
endif

sim_objs = $(patsubst %,$(SIM_OUT)/obj/%.o,$(basename $(1)))
SIM_OBJ  := $(call sim_objs,$(SIM_SRC))
LVGL_OBJ := $(call sim_objs,$(LVGL_SRC))

sim: $(SIM_BIN)

$(SIM_BIN): $(SIM_OBJ) $(SIM_OUT)/liblvgl.a
	$(HOSTCC) $(SIM_OBJ) $(SIM_OUT)/liblvgl.a $(SIM_LIBS) -o $@

$(SIM_OUT)/liblvgl.a: $(LVGL_OBJ)
	@rm -f $@
	ar rcs $@ $^

# LVGL as it is, with our lv_conf.h (gui/) and without our warnings
$(SIM_OUT)/obj/$(LVGL)/%.o: $(LVGL)/%.c
	@mkdir -p $(dir $@)
	@$(HOSTCC) -O2 -w -MMD -MP -Isim/include -Igui -Irtos -I$(LVGL) -DLV_CONF_INCLUDE_SIMPLE -c $< -o $@

$(SIM_OUT)/obj/%.o: %.c
	@mkdir -p $(dir $@)
	$(HOSTCC) $(SIM_CFLAGS) -c $< -o $@

# gcc on the PC at -O1 sees a CRC of wd[0..n+1] as reading it before it
# is written (dch_put: all n + 2 bytes are, first); the ARM build does not
$(SIM_OUT)/obj/modes/ysf_core.o: SIM_CFLAGS += -Wno-maybe-uninitialized

# the default layout goes in by .incbin, which -MMD does not see
$(SIM_OUT)/obj/sim/layout.o: ui/layout/main.jsonc

.PHONY: sim

-include $(shell find $(SIM_OUT) -name '*.d' 2>/dev/null)

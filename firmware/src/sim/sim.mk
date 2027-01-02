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

include apps/pages.mk
HOSTCC  ?= gcc
SAN     ?= 0
SIM_OUT := $(if $(filter 1,$(SAN)),build/sim-san,build/sim)
SIM_BIN := $(SIM_OUT)/shackbox-sim
LVGL    ?= third_party/lvgl

SDL ?= $(if $(shell command -v sdl2-config 2>/dev/null),1,0)

# the app's files, but main.c (sim/sim_main.c has its loop) and what the
# simulator stands in for (sim/stubs.c, sim/feeds.c)
SIM_NOT := app/main.c
# the online update's radio side (app/update.c and friends, the Wi-Fi
# transport and its task): no card or Wi-Fi to run them on here;
# sim/fake_update.c stands in for upd_run.h (idle, nothing offered), and
# SET > Online Update's page (upd_ui.c, upd_view.c) is the real one
SIM_NOT += app/update.c app/upd_sweep.c app/update_cmd.c app/upd_run.c app/upd_net.c
# the radio's start on its FPGA design: no DSP here (sim_main.c fpga_started)
SIM_NOT += app/fpga_start.c
# FreeDV (VA3BPF's, on codec2 fetched into third_party/codec2 and built for
# the radio only): sim/fake_fdv.c stands in
SIM_NOT += modes/fdv.c modes/fdv_port.c modes/fdv_neon.c
# JS8's receiver, sender and page: APPS\JS8.BIN's (src/Makefile JS8_SRC), not
# APP.BIN's; APP.BIN has only its tile (app/app_tiles.c), which starts the app
SIM_NOT += app/js8_inbox.c app/js8_dict.c app/js8_rx.c app/js8_tx.c app/js8_ui.c
# the pages that transmit and are apps now (apps/pages.mk TX_PAGE_APPS)
SIM_NOT += app/hell_rx.c app/hell_tx.c app/hell_ui.c app/feld_tx.c app/ardop.c app/ardop_tx.c app/ardop_id.c app/ardop_ui.c app/rtty_ui.c app/rtty_tx.c app/psk_ui.c app/psk_tx.c app/olivia_ui.c app/olivia_rx.c app/olivia_tx.c app/sstv_pd.c app/sstv_rx.c app/sstv_tx.c app/sstv_ui.c
# the logbook writer and its SNTP time source use crates/logbook / crates/sntp
# (the C interface); the simulator does not link that library, so sim/fake_qso.c
# stands in for them (the on-card log and the network are not in the simulator)
SIM_NOT += app/qso_log.c app/qso_ntp.c
# the needed-flags module links the award-rules engine (sbx_needed_*), which
# the simulator does not link: sim/fake_needed.c stands in (flags off)
SIM_NOT += app/needed.c
# no dated S-meter readings here: sim/fake_chan.c hears an empty channel
SIM_NOT += app/chan_clear.c
# LOOK UP online: the library's callbook readers are not linked here;
# sim/fake_modes.c stands in (as with the row OFF)
SIM_NOT += app/lookup_net.c
# AllStar's link: the protocol library and Wi-Fi are not here; sim/fake_allstar.c stands in
SIM_NOT += app/as_node.c app/as_run.c
# EchoLink the same: sim/fake_echolink.c
SIM_NOT += app/el_node.c app/el_run.c app/net_audio.c
SIM_SRC := $(filter-out $(SIM_NOT),$(wildcard app/*.c)) \
           $(wildcard ui/*.c ui/fonts/*.c) apps/map/map_draw.c gui/lv_port.c gui/tiles.c \
           lib/lib.c lib/json.c lib/app_image.c lib/handover.c lib/launch.c lib/launch_cp.c lib/ui_inject.c fs/fat.c fs/fat_wipe.c fs/sd_paths.c fs/pack.c fs/pack_card.c tests/host/host.c tests/host/psk_gen.c \
           $(filter-out $(SIM_NOT),$(wildcard modes/*.c vocoder/*.c)) rtos/settings.c rtos/ontime.c remote/card.c drivers/rtc_rx8803.c \
           drivers/keys.c drivers/dials.c drivers/bt_frames.c drivers/passband.c drivers/tx_eq.c drivers/filpreset.c drivers/tx_guard.c drivers/ssb_rx.c drivers/mod_in.c drivers/rx_dsp.c drivers/cw_key.c drivers/flash_wait.c drivers/duplex.c drivers/txfreq.c drivers/tone_sql.c drivers/fm_sql.c drivers/chan_listen.c drivers/vox.c \
           apps/kit/kit_radio.c apps/map/map_draw.c apps/hamclock/hc_ui.c apps/hamclock/hc_stations.c apps/hamclock/hc_clock.c \
           $(filter-out sim/sdk_sim.c sim/sim_app.c sim/label_fit.c sim/js8_fit.c sim/jt9_fit.c sim/qso_card.c,$(wildcard sim/*.c))
# the card apps that are ShackBox pages (docs/APP_PLATFORM.md): a program
# of each, its sources and the kit's page over the rest of the simulator
# (what an app has a version of its own of, its text decoder's task, is
# the app's: the first one linked)
SIM_KIT  := sim/sim_app.c apps/kit/kit_page.c apps/kit/kit_scan.c apps/kit/kit_knob.c apps/kit/kit_tune.c apps/kit/kit_guard.c apps/kit/kit_launch.c apps/kit/kit_qso.c apps/kit/kit_scope.c apps/kit/kit_ui.c apps/kit/kit_status.c apps/rxkit/rx_clock.c apps/kit/kit_station.c
SIM_APPS := $(PAGE_APPS) $(TX_PAGE_APPS) $(TEMPLATE_APPS)
LVGL_SRC := $(shell find $(LVGL)/src -name '*.c' 2>/dev/null)

SIM_INC := -Isim/include -Isim -Iapp -Iapps/hamclock -Iapps/cwskim -Iapps/wefax -Iapps/ale $(PAGE_INC) -Itests/host -Iinclude -Ilib -Idrivers -Ifs -Iremote -Irtos \
           -Igui -Iui -I$(LVGL) -Iwifi -Imodes -Ivocoder -DLV_CONF_INCLUDE_SIMPLE
# as the host tests (src/Makefile, test): no format checks, as uint32_t is
# unsigned long on ARM (%lu) and unsigned int here
SIM_CFLAGS := -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-format -fno-builtin \
              -fno-tree-loop-distribute-patterns -MMD -MP \
              -include sim/include/sim_pre.h $(SIM_INC) -DSIM=1 -DUTC_CLOCK_FLOOR=1735689600u -DONTIME_FLOOR=1735689600u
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
# the APRS radar's street map draws with MAP.BIN's own lines (app/aprs_map.c)
SIM_SRC += apps/map/map_draw.c
SIM_SRC += wifi/wifi_nets.c
SIM_SRC += lib/dns_msg.c

sim_objs = $(patsubst %,$(SIM_OUT)/obj/%.o,$(basename $(1)))
SIM_OBJ  := $(sort $(call sim_objs,$(SIM_SRC)))
LVGL_OBJ := $(call sim_objs,$(LVGL_SRC))
# PICTURE's SEND: to sim/fake_pic_send.c, which hands on to app/dv_send.c unless a script says "dvpic on"
$(call sim_objs,app/pic.c app/pic_ui.c): SIM_CFLAGS += -Ddv_send_pic_start=sim_pic_start \
    -Ddv_send_busy=sim_pic_busy -Ddv_send_pic_at=sim_pic_at -Ddv_send_stop=sim_pic_stop \
    -Ddv_send_talking=sim_pic_talking
# MENU > DV GW: to sim/fake_hotspot.c, which hands on to app/hotspot.c and hs_net.c unless a script says "hotlook dmr"
$(call sim_objs,app/hotspot_ui.c app/hs_live_ui.c): SIM_CFLAGS += -Dhotspot_status=sim_hs_status -Dhotspot_nets_get=sim_hs_nets \
    -Dhs_net_heard_ui=sim_hs_heard
# a scan in a digital voice mode: the decoder's frames where "busy" says a station is
$(call sim_objs,app/scan_ui.c): SIM_CFLAGS += -Ddv_look_count=sim_dv_count
# the SWR trip's box: "swrtrip" in a script
$(call sim_objs,app/tx_box_ui.c): SIM_CFLAGS += -Dtx_guard_latched=sim_guard_latched -Dtx_guard_clear=sim_guard_clear

# The label-fit host test's render harness (tools/test_label_fit.py,
# sim/label_fit.c) for the receive-only card apps whose decoder is the Rust
# library, which the simulator cannot build: one small program per app, the
# app's screen with the real LVGL and fonts, the library stood in for. Each
# links only the app, the harness, rx_ui.c, fit.c (sim_fit_all) and lib.c
# against LVGL; its objects are the sim's own. LABELFIT_APPS is set here,
# before the sim: target below uses it, so `make sim` builds each -fit.
LABELFIT_APPS   := CWSKIM WEFAX ALE

sim: $(SIM_BIN) $(foreach a,$(SIM_APPS),$(SIM_OUT)/$(a)-sim) \
     $(foreach a,$(LABELFIT_APPS),$(SIM_OUT)/$(a)-fit) $(SIM_OUT)/JS8-fit $(SIM_OUT)/JT9-fit $(SIM_OUT)/QSO-card

CWSKIM_FIT_SRC  := apps/cwskim/cwskim_app.c
WEFAX_FIT_SRC   := apps/wefax/wefax_app.c apps/wefax/wefax_st.c
ALE_FIT_SRC     := apps/ale/ale_app.c apps/kit/kit_scan.c
LABELFIT_COMMON := sim/label_fit.c sim/fit.c apps/rxkit/rx_ui.c lib/lib.c
define label_fit
$(SIM_OUT)/$(1)-fit: $(call sim_objs,$($(1)_FIT_SRC) $(LABELFIT_COMMON)) $(SIM_OUT)/liblvgl.a
	$(HOSTCC) $$^ $(SIM_LIBS) -Wl,-z,muldefs -o $$@
endef
$(foreach a,$(LABELFIT_APPS),$(eval $(call label_fit,$(a))))
# JS8.BIN's page, which draws its own screen too: a harness of its own
$(SIM_OUT)/JS8-fit: $(call sim_objs,app/js8_ui.c sim/js8_fit.c sim/fit.c lib/lib.c ui/fonts/semi_14.c) $(SIM_OUT)/liblvgl.a
	$(HOSTCC) $^ $(SIM_LIBS) -Wl,-z,muldefs -o $@

# JT9.BIN's (sim/jt9_fit.c includes weak_app.c)
$(call sim_objs,sim/jt9_fit.c): SIM_CFLAGS += -Iapps/weak -Iapps/rxkit
$(SIM_OUT)/JT9-fit: $(call sim_objs,sim/jt9_fit.c apps/weak/jt9_msg.c apps/rxkit/rx_ui.c sim/fit.c lib/lib.c) $(SIM_OUT)/liblvgl.a
	$(HOSTCC) $^ $(SIM_LIBS) -Wl,-z,muldefs -o $@

# The LOG card every card app shares (apps/kit/kit_qso.c), with the real
# popups and call entry: never over STOP (sim/qso_card.c)
$(SIM_OUT)/QSO-card: $(call sim_objs,apps/kit/kit_qso.c sim/qso_card.c lib/lib.c ui/lang.c ui/str_en.c ui/popup.c ui/entry.c ui/theme.c ui/theme_set.c $(wildcard ui/fonts/*.c)) $(SIM_OUT)/liblvgl.a
	$(HOSTCC) $^ $(SIM_LIBS) -Wl,-z,muldefs -o $@

# (Wi-Fi is made up here: sim/fake_hw.c, sim/sim_app.c)
define sim_app
$(SIM_OUT)/$(1)-sim: $(call sim_objs,$(filter-out $(KIT_WIFI_SRC) wifi/%,$($(1)_PAGE)) $(SIM_KIT)) $(filter-out $(SIM_OUT)/obj/sim/sim_main.o,$(SIM_OBJ)) $(SIM_OUT)/liblvgl.a
	$(HOSTCC) $$^ $(SIM_LIBS) -Wl,-z,muldefs -o $$@
endef
$(foreach a,$(SIM_APPS),$(eval $(call sim_app,$(a))))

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

# The SDK's simulator (tools/make_sdk.py, sim/sdk_sim.c): the kit's page and
# parts, the look and a small made-up receiver, nothing of ShackBox behind
# them. "sdk-sim" builds the objects and lists them; make_sdk.py joins them
SDK_SIM := sim/sdk_sim.c sim/sim_rtos.c sim/fit.c sim/png.c tests/host/host.c \
           $(addprefix apps/kit/,kit_page.c kit_scan.c kit_knob.c kit_tune.c kit_guard.c kit_ui.c kit_radio.c kit_launch.c kit_file.c kit_listen.c kit_task.c) \
           apps/rxkit/rx_clock.c app/timeset.c app/dig_half.c drivers/keys.c drivers/dials.c drivers/radio_band.c \
           lib/lib.c lib/app_image.c lib/handover.c lib/launch.c lib/launch_cp.c lib/ui_inject.c fs/fat.c fs/sd_paths.c \
           gui/lv_port.c gui/tiles.c ui/status_bar.c ui/popup.c ui/theme.c ui/theme_set.c ui/level_box.c ui/lang.c ui/str_en.c \
           $(wildcard ui/fonts/*.c)
sdk-sim: $(sort $(call sim_objs,$(SDK_SIM))) $(SIM_OUT)/liblvgl.a
	@echo SDK_SIM $^
.PHONY: sdk-sim

# the short soak: open and close every page and every app many times in a
# random order and watch memory come back (tools/soak_pages.py,
# tools/soak_apps.py; docs/cloud/b4-soak.md). Runs with the other simulator
# tests, under a minute. The long soak is `python3 tools/soak_*.py --long`,
# and `--san` uses the sanitizer build (make -C src sim SAN=1).
soak: sim
	python3 ../tools/soak_pages.py
	python3 ../tools/soak_apps.py

.PHONY: sim soak

-include $(shell find $(SIM_OUT) -name '*.d' 2>/dev/null)

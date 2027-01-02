# The programs for the card:
#   build/BOOT.BIN          the boot stage
#   build/app/APP.BIN       the radio program (FreeRTOS, LVGL)
#
#   make                    both
#   make boot | app
#   make clean
# Copy BOOT.BIN and APP.BIN to \IC-705 on the card once (the hook, ../hook,
# loads BOOT.BIN); after that tools/ic705_update.py sends them over USB.
# FreeRTOS and LVGL are fetched into third_party/ at fixed tags, TI's
# SimpleLink Wi-Fi host driver (BSD-3) from Zephyr's hal_ti at a fixed
# commit, codec2 (LGPL-2.1, FreeDV's modems and vocoders) at a fixed tag.
#
#   make BOARD=NAME         for another radio: board/NAME/build.mk (the
#                           default, ic705, is the only one here so far)

BOARD ?= ic705
ifeq ($(wildcard board/$(BOARD)/build.mk),)
$(error unknown BOARD '$(BOARD)': there is no board/$(BOARD)/build.mk)
endif
.DEFAULT_GOAL := all

CROSS   ?= arm-none-eabi-
CC      := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
NM      := $(CROSS)nm
OBJDUMP := $(CROSS)objdump
MKBOOT  := python3 ../tools/mkboot.py
OUT     := build

FREERTOS_TAG := V11.1.0
FREERTOS     := third_party/FreeRTOS-Kernel
PORT         := $(FREERTOS)/portable/GCC/ARM_CA9
LVGL_TAG     := v9.2.2
LVGL         := third_party/lvgl

SIMPLELINK_SHA := ea2fbe6f88d702191df43b2f42f3a6b674bdcb17
SIMPLELINK     := third_party/simplelink
SL_SRC         := $(SIMPLELINK)/ti/drivers/net/wifi/source

fetch = git -c advice.detachedHead=false clone -q --depth 1 --branch $(1) $(2) $(3)
$(if $(wildcard $(FREERTOS)/tasks.c),,$(shell $(call fetch,$(FREERTOS_TAG),https://github.com/FreeRTOS/FreeRTOS-Kernel.git,$(FREERTOS)) >&2))
$(if $(wildcard $(LVGL)/lvgl.h),,$(shell $(call fetch,$(LVGL_TAG),https://github.com/lvgl/lvgl.git,$(LVGL)) >&2))
# only the driver's folder; TI's porting/ goes: ours is wifi/port
fetch_sl = rm -rf $(SIMPLELINK) $(SIMPLELINK).tmp && \
    git clone -q --filter=blob:none --no-checkout https://github.com/zephyrproject-rtos/hal_ti.git $(SIMPLELINK).tmp && \
    git -C $(SIMPLELINK).tmp sparse-checkout set simplelink/source/ti/drivers/net/wifi && \
    git -C $(SIMPLELINK).tmp -c advice.detachedHead=false checkout -q $(SIMPLELINK_SHA) && \
    mkdir -p $(SIMPLELINK) && cp -r $(SIMPLELINK).tmp/simplelink/source/ti $(SIMPLELINK)/ && \
    rm -rf $(SIMPLELINK)/ti/drivers/net/wifi/porting $(SIMPLELINK).tmp
$(if $(wildcard $(SL_SRC)/driver.c),,$(shell $(fetch_sl) >&2))

# codec2 1.3.0, its last release with the voice modes (later ones have the
# data modes only)
CODEC2_TAG := 1.3.0
CODEC2     := third_party/codec2
C2         := $(CODEC2)/src
$(if $(wildcard $(C2)/freedv_api.c),,$(shell $(call fetch,$(CODEC2_TAG),https://github.com/drowe67/codec2.git,$(CODEC2)) >&2))

# -mno-unaligned-access: with the MMU off every access is strongly ordered
# and an unaligned one faults, so GCC must not merge byte loads
CFLAGS := -mcpu=cortex-a9 -marm -O2 -ffreestanding -nostdlib \
          -fno-tree-loop-distribute-patterns -mno-unaligned-access \
          -ffunction-sections -fdata-sections \
          -Wall -Wextra -Wno-unused-parameter -MMD -MP \
          -Iinclude -Ilib -Idrivers -Ifs -Iremote \
          -Irtos -I$(FREERTOS)/include -I$(PORT) \
          -Igui -Iui -I$(LVGL) -DLV_CONF_INCLUDE_SIMPLE -Iwifi
# newlib's libm, its build for the VFP (codec2's maths, modes/fdv_port.c):
# linked only where FreeDV is (FREEDV below)
LIBM   := $(shell $(CC) -mcpu=cortex-a9 -marm -mfloat-abi=softfp -mfpu=neon -print-file-name=libm.a)
LDLIBS := -Wl,--gc-sections -lgcc

LIB     := lib/lib.c lib/draw.c lib/log.c lib/log_card.c lib/mmu.c lib/json.c lib/mmu_off.S \
           lib/app_image.c lib/handover.c lib/launch.c lib/launch_cp.c app/sha256.c
DRIVERS := drivers/sd.c drivers/usb.c drivers/usb_desc.c drivers/lcd.c drivers/power.c drivers/sublink.c \
           drivers/keys.c drivers/dials.c drivers/adc.c drivers/touch.c \
           drivers/eeprom.c drivers/i2c.c drivers/charger.c drivers/charge_off.c drivers/rtc_rx8803.c drivers/input.c drivers/dsp.c drivers/rf.c drivers/radio.c drivers/radio_band.c drivers/rx800.c drivers/fpga_link.c drivers/tone_sql.c \
           drivers/scope_rx.c drivers/call_rx.c drivers/bt.c drivers/bt_frames.c drivers/gps.c \
           drivers/play_tx.c drivers/passband.c drivers/filpreset.c drivers/codec_info.c drivers/dsp_load.c drivers/tx_guard.c drivers/ssb_rx.c drivers/mod_in.c \
           drivers/fpga_test.c drivers/wdt.c drivers/cw_key.c drivers/alc_peak.c drivers/audio_pair.c drivers/flash_wait.c drivers/rx_dsp.c drivers/duplex.c drivers/txfreq.c drivers/tx_eq.c
DRIVERS += drivers/fm_sql.c       # FM's noise squelch (#116)
DRIVERS += drivers/rx_look.c      # the readings dated, for the scans
DRIVERS += drivers/chan_busy.c    # is a code plug channel free (its transmit rule)
DRIVERS += drivers/chan_listen.c  # is anybody on the frequency, before a call of the radio's own (#308)
DRIVERS += drivers/vox.c          # VOX (#118)
DRIVERS += drivers/tx_leave.c     # the transmitter off before the program ends
FS      := fs/fat.c fs/pack.c fs/sd_paths.c
REMOTE  := remote/console.c remote/transfer.c remote/settings_put.c remote/debug.c remote/card.c \
           remote/restart.c remote/dsp_cmd.c remote/guard.c remote/tramp.S
COMMON  := $(REMOTE) $(LIB) $(DRIVERS) $(FS)
RTOS    := rtos/start.S rtos/irq.c rtos/tick.c rtos/hooks.c rtos/locks.c rtos/watchdog.c \
           rtos/remote_task.c rtos/ontime.c rtos/ontime_pass.c rtos/settings.c rtos/heap.c rtos/boot_gap.c \
           $(FREERTOS)/tasks.c $(FREERTOS)/list.c $(FREERTOS)/queue.c \
           $(FREERTOS)/timers.c $(FREERTOS)/portable/MemMang/heap_5.c \
           $(PORT)/port.c $(PORT)/portASM.S
# the screen's words: ShackBox's own table, the card apps' texts not in it
# (ui/lang/apps.txt, tools/lang.py); an app links ui/str_en.c, all of them
GUI     := gui/lv_port.c gui/tiles.c $(filter-out ui/str_en.c,$(wildcard ui/*.c ui/fonts/*.c)) \
           ui/lang/str_en_base.c ui/layout_default.S \
           $(shell find $(LVGL)/src -name '*.c' 2>/dev/null)

BOOT_SRC   := boot/start.S boot/main.c boot/screen.c $(COMMON)
# the vocoders, in float on the VFP (start.S switches it on; FPU_CFLAGS below)
VOCODER    := vocoder/ambe_enc.c vocoder/ambe_dec.c vocoder/ambe_frame.c vocoder/ambe_parms.c \
              vocoder/ambe_tables.c vocoder/ambe_dstar_tables.c vocoder/vmath.c vocoder/voc_bench.c \
              vocoder/voc_up6.c vocoder/imbe_dec.c vocoder/imbe_frame.c vocoder/imbe_parms.c \
              vocoder/imbe_tables.c vocoder/c2dec.c vocoder/imbe_enc.c vocoder/imbe_ana.c vocoder/imbe_ana_tables.c
# the digital modes on the ARM (modes/modes.h): float too
MODES      := modes/m17.c modes/m17_core.c modes/m17_demod.c modes/fsk4.c modes/crc.c modes/txmod.c \
              modes/c2enc.c modes/dsp_math.c modes/dv_call.c modes/dv_feed.c modes/dmr.c modes/dmr_rpt.c modes/dmr_rptx.c modes/dmr_demod.c modes/dmr_l2.c \
              modes/p25.c modes/p25_demod.c modes/p25_frame.c modes/p25_fec.c modes/p25_tsbk.c \
              modes/ysf.c modes/ysf_core.c modes/nxdn.c modes/nxdn_core.c \
              modes/dstar.c modes/dstar_core.c modes/dstar_demod.c modes/dv_filter.c modes/rds.c \
              modes/dv_area.c modes/dprs.c modes/dv_tx.c
# FreeDV 700D, 700E and 1600 from codec2 (modes/fdv.c): the library's files
# those modes use, and its codebooks, made from its tables by its own
# generate_codebook, built for the PC
C2_SRC     := $(addprefix $(C2)/,lpc.c nlp.c postfilter.c sine.c codec2.c codec2_fft.c cohpsk.c \
                 codec2_fifo.c fdmdv.c kiss_fft.c kiss_fftr.c interp.c lsp.c mbest.c newamp1.c \
                 ofdm.c ofdm_mode.c phase.c quantise.c pack.c golay23.c freedv_api.c freedv_1600.c \
                 freedv_700.c freedv_2020.c freedv_fsk.c freedv_vhf_framing.c freedv_data_channel.c \
                 fsk.c fmfsk.c varicode.c modem_stats.c mpdecode_core.c phi0.c gp_interleaver.c \
                 interldpc.c filter.c HRA_112_112.c HRA_56_56.c ldpc_codes.c reliable_text.c \
                 lpcnet_freq.c linreg.c)
C2_GEN     := $(OUT)/gen
C2_BOOKS   := codebook codebookd codebookjmv codebookge codebooknewamp1 codebooknewamp1_energy
C2_BOOK_C  := $(patsubst %,$(C2_GEN)/%.c,$(C2_BOOKS))
CODEC2_SRC := $(C2_SRC) $(C2_BOOK_C)
# FreeDV's mode on the ARM (VA3BPF's) and codec2: FREEDV.BIN's (apps/freedv),
# APP.BIN's only with FREEDV=1 (below)
FDV_SRC    := modes/fdv.c modes/fdv_port.c modes/fdv_neon.c $(CODEC2_SRC)
# Wi-Fi: the module's port and task, and TI's host driver
SL_FILES   := $(addprefix $(SL_SRC)/,device.c driver.c flowcont.c fs.c netapp.c netcfg.c netutil.c nonos.c \
                         sl_socket.c wlan.c)
WIFI       := wifi/nwp.c wifi/nwp_note.c wifi/nwp_pass.c wifi/wifi.c wifi/wifi_nets.c wifi/netcon.c wifi/web.c wifi/web_enc.c wifi/web_guard.c wifi/web_sess.c wifi/web_page.S wifi/hamclock_page.S wifi/udp_peer.c wifi/udp_bcast.c wifi/udp_psk.c wifi/udp_ntp.c wifi/tcp_client.c wifi/tcp_stream.c lib/dns_msg.c wifi/wifi_roots.c wifi/tci.c wifi/tci_server.c \
              $(SL_FILES)
APP_SRC := app/main.c app/chan_clear.c drivers/chan_tone.c app/hs_save.c app/hs_save_ui.c app/hs_ids_ui.c app/ntp_ui.c app/hs_live.c app/hs_live_ui.c app/hsp_ui.c app/hs_login.c app/sys_check.c app/sys_check_ui.c app/menu_lay.c app/menu_card.c app/dup_ui.c app/lookup_ui.c app/station_live.c app/panel_ctl.c app/station_radio.c app/station_feed.c app/civil.c lib/ui_inject.c fs/sd_move.c app/eebackup.c app/radio_region.c app/tx_enable.c app/radio_ui.c app/ui_cmd.c app/dsp_files.c app/fpga_choice.c app/fpga_start.c app/ids.c app/ids_csv.c app/ids_make.c app/call_log.c app/call_ui.c app/call_alert.c app/alert_tone.c app/beep.c app/call_alert_ui.c app/menu_ui.c app/menu_nav.c app/gps_ui.c app/track_log.c app/track_card.c app/refcal.c app/refcal_ui.c app/wifi_ui.c app/battery_ui.c app/battery_est.c app/memory.c app/memory_ui.c app/chirp_csv.c app/chirp_file.c app/scan_look.c app/scan_time.c app/scan_cmd.c app/scan.c app/scanner.c app/scanner_sets.c app/csv_edit.c app/scanner_found.c app/dv_look.c app/scanner_log.c app/scanner_file.c app/scanner_ui.c app/scan_ui.c app/ft8_slot.c app/ft8_rx.c app/ft8_ui.c app/audio_spec.c app/ft8_tx.c app/dig_text.c app/dig_half.c app/dig_tune.c app/dig_rx.c app/dig_ui.c app/cw_ui.c app/cw_coach.c app/cw_fix.c app/cw_coach_ui.c app/gen_tx.c app/dv_tx_cmd.c app/dv_send.c app/xvert.c app/xvert_run.c app/xvert_ui.c app/dprs_tx.c app/dv_send_ui.c app/sweep_tx.c app/bt_ui.c app/bt_cmd.c app/others.c app/others_ui.c app/display.c app/display_ui.c app/sleep.c app/sleep_run.c app/meters.c app/meter_ui.c app/swr_ui.c app/sd_text.c app/sdcard.c app/sdcard_ui.c app/aprs_view.c app/aprs_note.c app/aprs_rx.c app/aprs_tx.c app/aprs_digi.c app/aprs_timer.c app/aprs_ui.c app/log_ui.c app/mpad.c app/mpad_ui.c app/station.c app/station_ui.c app/setup_wiz.c app/setup_ui.c app/tone_ui.c app/txeq_ui.c app/filter_ui.c app/rx_filter.c app/conn.c app/conn_ui.c app/apo.c app/timeset.c app/tz.c app/tz_tab.c app/tz_clock.c app/dv_cs.c app/rpt.c app/kmem.c app/kmem_file.c app/kmem_ui.c app/tuner.c app/tuner_ui.c app/tuner_run.c app/dr.c app/dr_ui.c app/cs_ui.c app/rpt_file.c app/dvmem_ui.c app/dv_set.c app/dv_set_ui.c app/dv_rpt_ui.c app/dv_reply_ui.c app/dtmf.c app/dtmf_ui.c app/picfile.c app/dvpic.c app/pic.c app/pic_ui.c app/dextra.c app/dvstream.c app/hotspot.c app/hotspot_json.c app/hotspot_ui.c app/net_voice.c app/net_voice_ui.c app/hs_core.c app/hbp.c app/m17net.c app/ysfnet.c app/hs_frame.c app/hs_pos.c app/hs_lookup.c app/hs_net.c app/hs_card.c app/hs_pass.c app/refl_list.c app/dvdir_pick.c app/dvdir_card.c app/hs_set.c app/hs_auto.c app/hs_multi.c app/hs_nets.c app/hs_tune.c app/hs_relay.c app/hs_air.c app/hs_xcode.c app/hs_fm.c app/hs_fm_out.c app/nt_core.c app/nt_tx.c app/nt_mic.c app/nt_enc.c app/nt.c wifi/bbs_page.S app/bbs_msg.c app/bbs_card.c app/bbs_mon.c app/bbs.c app/bbs_ui.c app/bbs_json.c app/bbs_cmd.c app/bbs_game.c app/zmach.c app/pkt_csma.c app/pkt_auto.c app/pkt_cfg.c app/pkt_link.c app/voc_wait.c app/voc_cmd.c $(WIFI) $(VOCODER) $(MODES) $(GUI) $(RTOS) $(COMMON) app/af_scope.c app/audio_ui.c app/recfile.c app/rec.c app/rec_ui.c app/dvmode_ui.c app/hell_strip.c app/sstv_pic.c app/ft8_view.c app/ft8_list.c app/ft8_bg.c app/maiden.c app/dtmf_det.c app/home_cfg.c app/home_seq.c app/http_req.c app/mqtt_pkt.c app/home.c app/home_ui.c app/wspr_slot.c app/wspr_rx.c app/wspr_tx.c app/wspr_ui.c app/wspr_hop.c app/splash.c app/start_why.c app/batt_low.c app/lang_card.c app/sun.c app/world_map.c app/prefix.c app/prefix_tab.c app/world_st.c app/world_feed.c app/world_file.c app/world_ui.c app/world_draw.c app/dmm_line.c app/dmm_stat.c app/dmm.c app/dmm_ui.c app/pota.c app/pota_spot.c app/pota_tune.c app/pota_card.c app/park_near.c app/pota_ui.c app/scout.c app/scout_run.c app/scout_ui.c app/rptdir.c app/rptlist.c app/rptdir_file.c app/card_lists.c app/rptdir_ui.c app/fd_net.c app/fd_ui.c app/autoid.c app/autoid_rx.c app/page_mem.c app/replay_buf.c app/replay.c app/vmem.c app/vmem_card.c app/vmem_ui.c app/civ.c app/civ_usb.c app/uac_rate.c app/usb_audio.c app/web_ptt.c app/theme_card.c app/contest.c app/contest_lib.c app/contest_card.c app/contest_ui.c app/emg.c app/emg_card.c app/emg_ui.c app/app_go.c app/app_tiles.c app/voice_set.c app/voice_radio.c app/voice_ui.c app/dig_cfg.c app/dig_cfg2.c app/morse_play.c app/startup_cw.c app/web_kbd.c app/web_kbd_lv.c app/cfg_file.c app/preset.c app/preset_ui.c app/pskrep.c app/pskrep_run.c app/macro_set.c app/macro_ui.c app/lookup_view.c app/https_get.c app/heard.c app/heard_run.c app/net_get.c app/lookup_cfg.c app/lookup_net.c app/card_check.c app/card_boot.c app/bug_report.c app/bug_card.c app/band_cmd.c app/prefix_name.c app/stn_look.c app/stn_cp.c app/stn_card.c app/stn_text.c app/stn_ui.c app/stn_guard.c app/stn_own.c app/stn_touch.c app/stn_offer.c app/stn_heard.c app/cp_card.c app/cp_call.c app/cp_list.c app/cp_ui.c app/cp_tune.c app/p25net.c app/nxdnnet.c app/qso_time.c app/qso_ntp.c app/qso_log.c app/qso_entry_logic.c app/qso_needed.c app/qso_entry.c app/qso_resolve.c app/hs_refl.c app/utc_clock.c app/call_path.c app/allstar.c app/as_link.c app/as_node.c app/as_run.c app/net_audio.c app/echolink.c app/el_node.c app/el_run.c app/el_ui.c app/as_ui.c app/capture.c app/capture_bmp.c app/vm_core.c app/vfo_ab.c app/mem_extra.c app/aprs_map.c app/aprs_map_card.c app/aprs_full.c app/aprs_scr.c app/aprs_sym.c apps/map/map_draw.c app/card_packs.c fs/pack_card.c app/mic_eq.c app/pic_alert.c app/pic_alert_ui.c app/tx_box_ui.c
# The online update (app/update.c, docs/cloud/update-radio.md): the card's
# side, the Wi-Fi transport (upd_net.c), the radio's glue and task
# (upd_run.c), the page SET > Online Update (upd_ui.c) and the console's
# "update" (update_cmd.c, a card folder standing in for the server). In
# every build since 2026-12-24 (about 40 KB of the program's RAM: the
# library's planner and checks ~28 KB of code, ours ~10 KB; the planner's
# state and the session's memory come from the heap while it runs).
# UPD_SEQ and UPD_CHANNEL: this build's release number and channel (0
# release, 1 beta) for the update's newer/older (update_keys.h): the
# release build sets them (docs/RELEASE_CHECKLIST.md); make clean first.
APP_SRC += app/update.c app/upd_sweep.c app/update_cmd.c app/upd_net.c app/inflate.c app/upd_run.c app/upd_view.c app/upd_ui.c
# The web page's microphone glue (app/web_mic.c, docs/WEB_MIC_DV.md): the
# web server (wifi/web.c POST /mic) forwards signed packets here; it only
# buffers, it never keys (the web PTT keys, as for the radio microphone)
APP_SRC += app/web_mic.c
# "is this station needed?" flags (app/needed.c, docs/cloud/b4-log-needed.md):
# the award-rules glue every list asks. Receive/display only; nothing keys
# or touches the network (the store lives in heap only while flags are ON).
APP_SRC += app/needed.c app/needed_who.c
# a call's DXCC entity (app/dxcc.c; the table: tools/mkdxcc.py)
APP_SRC += app/dxcc.c app/dxcc_tab.c app/flags.c app/flags_tab.c
# the needed flags' card owner (app/needed_card.c): loads/rebuilds
# BOOK\NEEDED.BIN on the remote task; receive/display only
APP_SRC += app/needed_card.c
$(OUT)/obj/app/ui_cmd.o: CFLAGS += -DSBX_UPDATE
UPD_SEQ ?= 0
UPD_CHANNEL ?= 1
$(OUT)/obj/app/upd_run.o $(OUT)/obj/app/update_cmd.o $(OUT)/obj/app/upd_ui.o: CFLAGS += -DUPD_SEQ=$(UPD_SEQ) -DUPD_CHAN=$(UPD_CHANNEL)

# "voc xbench" (the hotspot's transcoder timed per pair, app/voc_cmd.c) and
# its bench code in hs_xcode.c: built only with XBENCH=1 (make clean first),
# to keep them out of the radio's RAM otherwise
XBENCH ?= 0
ifeq ($(XBENCH),1)
$(OUT)/obj/app/voc_cmd.o $(OUT)/obj/app/hs_xcode.o: CFLAGS += -DHS_XC_BENCH=1
endif

# The 800 MHz receive-only build option (drivers/rx800.h, docs/RX800.md):
# on only with RX800=1 (make clean first: radio.c, radio_band.c, menu_ui.c
# and main.c change with -DSBX_RX800). Opens 851..868 MHz (the 800 MHz
# public-safety band) for RECEIVE ONLY by the V/UHF LO's harmonic, minus
# whatever would let the passband, an image or a harmonic product reach the
# US cellular segments; nothing transmits up there. drivers/rx800.c is in
# DRIVERS (COMMON) in every build, so BOOT, APP and the apps (KIT_SRC) all
# link it; without RX800=1 nothing calls it and --gc-sections drops it.
# The SET item (SET > Function > 800 MHz RX) is OFF by default.
# Bench builds only (Bruce, 2026-12-23): TXCAP=10, 25 or 50 builds the
# transmit power cap TX_GUARD_POWER_MAX_PCT (drivers/tx_guard.h) at that
# lower point of the drive table instead of the release's 100 % (Bruce,
# 2026-12-24: full power for v0.6.0) (make clean first). tx_guard.h
# refuses any other value; SET > Function > Max TX Power starts at 100 %
# (TX_GUARD_MAX_POWER_DEFAULT) and holds the drive under the cap either way.
TXCAP ?=
ifneq ($(TXCAP),)
CFLAGS += -DTX_GUARD_POWER_MAX_PCT=$(TXCAP)
endif

# The bug report (app/bug_card.h, docs/BUG_REPORT.md; SET > SD Card and SET >
# System Check): in every build since rc.3 (#84). BUGRPT=0 leaves the SD Card
# page's key out.
BUGRPT ?= 1
ifeq ($(BUGRPT),1)
CFLAGS += -DSBX_BUGRPT
endif
RX800 ?= 0
ifeq ($(RX800),1)
CFLAGS += -DSBX_RX800
endif

# FreeDV (modes/fdv.c on codec2, VA3BPF's #71) is an app of its own,
# FREEDV.BIN (apps/freedv, docs/FREEDV.md): APP.BIN runs from RAM, and
# codec2 and the modem take about 435 KB of it, more than the RAM floor
# (RAM_MARGIN) leaves. FREEDV=1 builds it into APP.BIN as well (make clean
# first: voc_cmd.c, radio_ui.c, call_ui.c and ui_cmd.c depend on it); room
# must be made first, as for UPDATE=1. With FREEDV=0 APP.BIN has no FreeDV
# mode (radio_fdv_here 0: refused by radio_mode_ok), no codec2 (fdv_absent.py
# checks the link) and no "voc fdv".
FREEDV ?= 0
ifeq ($(FREEDV),1)
APP_SRC += $(FDV_SRC)
APP_LIBM := $(LIBM)
$(OUT)/obj/app/voc_cmd.o $(OUT)/obj/app/radio_ui.o $(OUT)/obj/app/call_ui.o $(OUT)/obj/app/ui_cmd.o: CFLAGS += -DSBX_FREEDV
endif

# the board's link scripts and load addresses; it may change the lists above
include board/$(BOARD)/build.mk

objs = $(patsubst %,$(OUT)/obj/%.o,$(basename $(1)))

all: boot app
boot: $(OUT)/BOOT.BIN
app: $(OUT)/app/APP.BIN

# image NAME, objects, link script, load address[, a check of the .elf][,
# mkboot.py's extra arguments][, the board's own packer when its loader does
# not read mkboot.py's header]
define image
$(OUT)/$(1): $(2) $(3)
	@mkdir -p $$(dir $$@)
	$(CC) $(CFLAGS) -T $(3) $(2) $$(LDLIBS) -o $$(basename $$@).elf
	@python3 ../tools/c_math.py --check $(NM) $$(basename $$@).elf $(2)
	$(5)
	$(OBJCOPY) -O binary $$(basename $$@).elf $$(basename $$@).raw
	$(if $(7),$(7),$(MKBOOT)) $$(basename $$@).raw $$@ --load $(4) $(6)
endef
$(eval $(call image,BOOT.BIN,$(call objs,$(BOOT_SRC)),$(BOOT_LINK),$(BOOT_LOAD),,,$(BOOT_PACK)))
# transmit phase 3 (docs/TX_STATUS.md), on the shared path (app/gen_tx.c)
APP_SRC += app/dtmf_tx.c app/vmem_send.c
# the PC's sound on the air (app/usb_tx.h): the PC carrier, its page
APP_SRC += app/usb_tx.c app/usb_tx_ui.c
# the apps on the card (app/apps.h, docs/APPS.md): MENU > TOOLS > APPS, the way back
APP_SRC += apps/kit/kit_radio.c         # the pages' parts shared with the apps (dig_ui.c)
$(OUT)/obj/app/dig_ui.o $(OUT)/obj/app/js8_ui.o: CFLAGS += -Iapps/kit
APP_SRC += app/apps.c app/apps_ui.c app/app_cmd.c
# the HamClock web page's feed and its card files (hamclock-web; left out of its merge)
APP_SRC += app/hc_feed.c app/hc_card.c
$(OUT)/obj/app/dtmf_tx.o: CFLAGS += -Imodes
# the staging area's parts (include/stage_mem.h, tools/stage_mem.py): put's
# and restart.c's room USB's window, APP.BIN's .stagemem inside its part and
# nothing else of it there, BOOT.BIN's file within the room (restart.c
# reads it there), nothing of an app's own in the part it lends; the RAM
# free printed with and without USB's budget (APP_USB_RESERVE)
STAGE_MEM_H := include/stage_mem.h
# ShackBox apps (docs/APPS.md): programs BOOT.BIN starts from \IC-705\APPS
# in ShackBox's place, each its own image from apps/kit (app_kit.h): the
# start, the radio as ShackBox starts it, the console, the screen, the
# shared transmit path and the way back. Not in "all": "make apps" (build.py
# makes them when the library has what they need). APP.BIN is not changed
# by them.
comma := ,
space := $(subst ,, )
# the kit's radio task (app_kit.c dsp_task), as deep as in ShackBox: its
# stack with 2 kB for a switch or an interrupt, and an AUDIO mode's stop,
# called by pointer (its own samples: xara_tx.c, 28 bytes); a page app's
# AUDIO modes' by name (apps/pages.mk NAME_AUDIO); off a code plug channel,
# app/cp_kit.c left() by radio_cp_leave
kit_dsp = python3 ../tools/stack_depth.py $(OBJDUMP) $(OUT)/apps/$(1).elf dsp_task apps/kit/app_kit.c:KIT_DSP_STACK 2048 --via left,$(or $($(1)_AUDIO),log_write)
# $(1)'s stacks at its link: the kit's radio task; the kit's gui task with the hooks it calls by
# app_def's pointers ($(2)), LVGL's recursion as ShackBox's (STACK_CHECK
# below); and the app's own task: TASK FILE:SIZE SPARE ... ($(3))
app_stacks = python3 ../tools/stack_depth.py $(OBJDUMP) $(OUT)/apps/$(1).elf gui_task apps/kit/app_kit.c:APP_KIT_GUI_STACK 3072 \
     --deep refr_obj=16$(comma)value=33 --call $(subst $(space),$(comma),$(2)) \
     && $(call kit_dsp,$(1)) $(if $(3),&& python3 ../tools/stack_depth.py $(OBJDUMP) $(OUT)/apps/$(1).elf $(3))
KIT_SRC  := apps/kit/app_kit.c wifi/nwp_note.c apps/kit/kit_ui.c apps/kit/kit_launch.c apps/kit/kit_radio.c apps/kit/kit_knob.c apps/kit/kit_knob_box.c apps/kit/kit_batt.c app/batt_low.c apps/kit/kit_status.c lib/ui_inject.c app/gen_tx.c app/chan_clear.c drivers/chan_tone.c app/dsp_files.c app/fpga_choice.c app/fpga_start.c app/radio_region.c \
            app/tx_enable.c app/cp_kit.c gui/lv_port.c gui/tiles.c $(shell find $(LVGL)/src -name '*.c' 2>/dev/null) \
            $(filter-out rtos/heap.c,$(RTOS)) $(COMMON)
# the station page (apps/kit/kit_station.h): ShackBox's own files, for a
# page app; CODEPLUG.BIN's reader when the firmware has it
KIT_STATION_SRC := apps/kit/kit_station.c app/stn_look.c app/stn_card.c app/qso_resolve.c app/stn_cp.c app/stn_text.c app/stn_ui.c app/stn_guard.c \
                   app/stn_touch.c app/lookup_view.c app/ids.c app/hs_pos.c app/maiden.c app/prefix.c \
                   app/prefix_tab.c app/prefix_name.c app/timeset.c app/civil.c $(wildcard app/cp_card.c)
# ... and for an app that draws its own screen: what the page is drawn with
KIT_STATION_OWN := $(KIT_STATION_SRC) $(wildcard ui/*.c ui/fonts/*.c)
# The apps that are ShackBox's own pages (apps/pages.mk): the kit's page
# (apps/kit/kit_page.c) and what the pages share, on the kit with a larger heap
include apps/pages.mk
# XARA (apps/xara/xara.h): the ARQ modem of shackbox-modes, its heap the
# app's free RAM (about 7 MB): no room left for the station page (KIT_STATION_OWN)
XARA_SRC := apps/xara/xara.c apps/xara/xara_tx.c apps/xara/xara_q.c apps/xara/xara_app.c apps/xara/xara_kit.c app/sstv_pic.c \
            $(filter-out apps/kit/app_kit.c,$(KIT_SRC))
# FreeDV (apps/freedv, docs/FREEDV.md): VA3BPF's FreeDV mode (modes/fdv.c)
# and codec2 (LGPL-2.1: fetched, built and linked as it is), the radio put
# in RADIO_FDV, the modem's task (fdv_run.c) and its page; the kit with a
# 1 MB FreeRTOS heap for codec2's malloc (fdv_kit.c), in its .bss
FREEDV_SRC := apps/freedv/fdv_app.c apps/freedv/fdv_run.c apps/freedv/fdv_kit.c modes/dv_call.c \
              vocoder/voc_up6.c vocoder/vmath.c apps/kit/kit_qso.c $(FDV_SRC) \
              $(KIT_STATION_OWN) $(filter-out apps/kit/app_kit.c,$(KIT_SRC))
# HAMCLOCK (apps/hamclock/hc_ui.h): the full-size world map (gray line, sun,
# moon, our place, the card's stations) and the LOOKUP view of the card's
# cached call records. Receive and display only; no heap (static buffers,
# fat_load), so no world_file/cfg_file: the land outline (WORLD.MAP) comes
# through world_card.c into the app's own buffers.
HAMCLOCK_SRC := apps/hamclock/hamclock_app.c apps/hamclock/hc_ui.c apps/hamclock/hc_stations.c \
            app/moon.c app/sun.c app/maiden.c app/world_map.c app/world_card.c app/world_st.c \
            app/lookup_view.c app/timeset.c app/hs_pos.c app/heard.c apps/hamclock/hc_clock.c \
            $(KIT_STATION_OWN) $(KIT_SRC)
# MAP (apps/map/map_ui.h): the offline street map (crates/mapfile) with the
# APRS and decoded stations (STATIONS.CSV via apps/hamclock/hc_stations.c)
# and our own place; receive and display only, so no --app-tx. No heap
# (static buffers), as HamClock.
MAP_SRC := apps/map/map_app.c apps/map/map_ui.c apps/map/map_render.c apps/map/map_draw.c \
           app/world_st.c app/maiden.c app/hs_pos.c app/world_map.c app/sun.c apps/hamclock/hc_stations.c \
           $(KIT_SRC)
# JS8 (apps/js8/js8_app.c): our JS8 receiver and sender (shackbox-modes'
# sbx_js8_*, from JS8Core, MIT), the receiver's memory the app's free RAM
# (0.2 to 1.6 MB by speed) and the JSC dictionary beside it (app/js8_dict.c,
# 3.7 MB, when the card has it); its screen app/js8_ui.c; transmit on gen_tx,
# TXG_SRC_JS8, locked by GEN_TX_BENCH_JS8 0
JS8_SRC  := apps/js8/js8_app.c apps/kit/kit_tx.c apps/kit/kit_qso.c app/js8_dict.c app/js8_inbox.c app/js8_rx.c app/js8_tx.c app/js8_ui.c \
            app/ft8_slot.c \
            $(KIT_STATION_OWN) $(KIT_SRC)
# The receive-only card apps (apps/rxkit/rx_feed.h, docs/APPS.md): the
# decoders APP.BIN has no RAM for, each on the kit's 16 kHz receive audio,
# 12 kHz through the library's converter, on a task of its own. Receive
# only, so no --app-tx: nothing in them asks for a transmission
# (tools/test_tx_paths.py; tests/test_cwskim.c and the others link
# tx_guard and see no request). Started from MENU > TOOLS > APPS (the
# card's app list): no tile, nothing in APP.BIN.
RXKIT_SRC := apps/rxkit/rx_feed.c apps/rxkit/rx_ui.c
# (apps/kit/kit_scan.c: the channels of ACARS, NAVTEX and ALE scanned)
# WEFAX (apps/wefax/wefax_run.h): HF weather fax charts on the screen
WEFAX_SRC := apps/wefax/wefax_app.c apps/wefax/wefax_run.c apps/wefax/wefax_kit.c apps/wefax/wefax_st.c \
             $(RXKIT_SRC) $(filter-out apps/kit/app_kit.c,$(KIT_SRC))
# JT9 (apps/weak/weak_run.h): JT9 receive, the slots cut by UTC (the
# hand-over's, then the app's own GPS or the PC's time), and its transmit
# (jt9_tx.h: on gen_tx, TXG_SRC_JT9, locked by GEN_TX_BENCH_JT9 0); MSK144 and FST4W (our own codes)
# compiled out (WEAK_OWN_CODES 0); the kit with a 512 KB FreeRTOS heap for
# the decoder's 160 KB stack (weak_kit.c)
WEAK_SRC := apps/weak/weak_app.c apps/weak/weak_run.c apps/weak/weak_kit.c apps/weak/jt9_tx.c apps/weak/jt9_msg.c \
            apps/kit/kit_tx.c apps/kit/kit_qso.c apps/kit/kit_guard.c apps/rxkit/rx_clock.c app/timeset.c \
            $(KIT_STATION_OWN) $(RXKIT_SRC) $(filter-out apps/kit/app_kit.c,$(KIT_SRC))
# CWSKIM (apps/cwskim/skim_run.h): the CW skimmer and its watch-list alerts
CWSKIM_SRC := apps/cwskim/cwskim_app.c apps/cwskim/skim_run.c apps/kit/kit_qso.c $(KIT_STATION_OWN) $(RXKIT_SRC) $(KIT_SRC)
# NWRSAME (apps/nwrsame/same_run.h): NOAA Weather Radio SAME / EAS alerts
NWRSAME_SRC := apps/nwrsame/nwrsame_app.c apps/nwrsame/same_run.c $(RXKIT_SRC) $(KIT_SRC)
# ALE (apps/ale/ale_run.h): 2G ALE receive, the heard-stations list
ALE_SRC := apps/ale/ale_app.c apps/ale/ale_run.c apps/kit/kit_scan.c $(RXKIT_SRC) $(KIT_SRC)
# The apps that are ShackBox's own pages: the kit's page and what they share
PAGE_KIT := apps/kit/app_kit_big.c apps/kit/kit_page.c apps/kit/kit_scan.c apps/kit/kit_tune.c apps/kit/kit_guard.c apps/kit/kit_scope.c apps/kit/kit_qso.c apps/rxkit/rx_clock.c \
            app/theme_card.c app/lang_card.c app/tz_clock.c app/tz.c app/tz_tab.c app/timeset.c app/page_mem.c \
            $(wildcard ui/*.c ui/fonts/*.c) $(filter-out apps/kit/app_kit.c,$(KIT_SRC))
$(OUT)/obj/apps/%.o: CFLAGS += $(PAGE_INC)
# (and app/'s files of the page apps: their pages are on the kit's page)
$(sort $(call objs,app/dig_cfg.c $(foreach a,$(PAGE_APPS) $(TX_PAGE_APPS),$(filter app/%,$($(a)_PAGE))))): CFLAGS += $(PAGE_INC)
APPS     := $(OUT)/apps/XARA.BIN $(OUT)/apps/HAMCLOCK.BIN $(OUT)/apps/MAP.BIN $(OUT)/apps/FREEDV.BIN $(OUT)/apps/JS8.BIN $(OUT)/apps/CWSKIM.BIN $(OUT)/apps/WEFAX.BIN $(OUT)/apps/JT9.BIN $(OUT)/apps/NWRSAME.BIN $(OUT)/apps/ALE.BIN \
            $(PAGE_APPS:%=$(OUT)/apps/%.BIN) $(TX_PAGE_APPS:%=$(OUT)/apps/%.BIN)
apps: $(APPS)
$(OUT)/obj/apps/%.o: CFLAGS += -Iapps/kit -Iapps/xara -Iapps/hamclock -Iapps/map -Iapps/rxkit -Iapp
$(OUT)/obj/apps/cwskim/%.o: CFLAGS += -Iapps/cwskim
$(OUT)/obj/apps/nwrsame/%.o: CFLAGS += -Iapps/nwrsame
$(OUT)/obj/apps/ale/%.o: CFLAGS += -Iapps/ale
$(OUT)/obj/apps/wefax/%.o: CFLAGS += -Iapps/wefax
$(OUT)/obj/apps/weak/%.o: CFLAGS += -Iapps/weak -Imodes
$(OUT)/obj/apps/freedv/%.o: CFLAGS += -Imodes -Ivocoder
$(OUT)/obj/apps/kit/kit_tx.o $(OUT)/obj/apps/kit/kit_disc.o: CFLAGS += -Imodes
$(OUT)/obj/apps/kit/kit_voice.o: CFLAGS += -Imodes -Ivocoder
# shackbox-modes' library (below): its default set here, before the first
# := line that reads it (tools/test_relink.py)
SBX_MODES_LIB ?= $(HOME)/shackbox-modes/target/armv7a-none-eabihf/release/libshackbox_modes.a
# Opt-in per-app static libraries (docs/cloud/b4-build-speed.md,
# firmware/tools/app_libs.py). With APP_LIBS set, a card app that has its own
# crates/sbx-ffi-<app> links libshackbox_ffi_<app>.a (only the shackbox-ffi
# modules it uses) instead of the whole libshackbox_modes.a, so a change to
# one mode crate relinks only the apps that use it, not every app. Build each
# with:  cargo build --release -p sbx-ffi-<app> --target armv7a-none-eabihf
# (it lands beside libshackbox_modes.a). Default (APP_LIBS empty): the whole
# library, byte-identical to before. Wired here for the standalone apps that
# link SBX_MODES_LIB directly; the page apps link SBX_MODES_FDV (c_math.py
# --rename of the library), so wiring them needs a per-app renamed copy too
# (see the doc); they are left on the whole library for now.
APP_LIB_DIR := $(dir $(SBX_MODES_LIB))
sbx_lib = $(if $(APP_LIBS),$(APP_LIB_DIR)libshackbox_ffi_$(shell echo $(1) | tr A-Z a-z).a,$(SBX_MODES_LIB))
$(OUT)/apps/XARA.BIN: LDLIBS := $(SBX_MODES_LIB) -Wl,--no-warn-mismatch $(LDLIBS)
$(eval $(call image,apps/XARA.BIN,$(call objs,$(XARA_SRC)),apps/kit/app.ld,0x20010400,\
    @python3 ../tools/app_room.py $(NM) $(OUT)/apps/XARA.elf && \
     python3 ../tools/stage_mem.py $(NM) $(STAGE_MEM_H) --app $(OUT)/apps/XARA.elf && \
     $(call app_stacks,XARA,gui_build gui_tick,xara_task apps/xara/xara.c:STACK 32768 --deep ~sort6stable=2$(comma)~quicksort=24),\
    --app XARA --app-version 0.1 --app-tx))
# HAMCLOCK.BIN: receive and display only, so no --app-tx. That flag is only
# a label in the app's header (APP_F_TX, lib/app_image.h), not a lock: what
# holds the transmitter in an app is the kit's path, the same as ShackBox's,
# tx_guard (radio_tx_ask) and Transmit OFF unless ShackBox handed it over ON
# (tx_enable_load_carried).
# HamClock's own code asks for no transmit at all.
$(OUT)/apps/HAMCLOCK.BIN: LDLIBS := $(call sbx_lib,HAMCLOCK) -Wl,--no-warn-mismatch $(LDLIBS)
$(eval $(call image,apps/HAMCLOCK.BIN,$(sort $(call objs,$(HAMCLOCK_SRC))),apps/kit/app.ld,0x20010400,\
    @python3 ../tools/app_room.py $(NM) $(OUT)/apps/HAMCLOCK.elf && \
     python3 ../tools/stage_mem.py $(NM) $(STAGE_MEM_H) --app $(OUT)/apps/HAMCLOCK.elf && \
     $(call app_stacks,HAMCLOCK,gui_build gui_tick on_input),\
    --app HAMCLOCK --app-version 0.1))
# MAP.BIN: receive and display only, so no --app-tx (its own code asks for
# no transmit; the kit's path still holds the transmitter). Static buffers,
# no heap, as HamClock.
$(OUT)/apps/MAP.BIN: LDLIBS := $(SBX_MODES_LIB) -Wl,--no-warn-mismatch $(LDLIBS)
$(eval $(call image,apps/MAP.BIN,$(call objs,$(MAP_SRC)),apps/kit/app.ld,0x20010400,\
    @python3 ../tools/app_room.py $(NM) $(OUT)/apps/MAP.elf && \
     python3 ../tools/stage_mem.py $(NM) $(STAGE_MEM_H) --app $(OUT)/apps/MAP.elf && \
     $(call app_stacks,MAP,gui_build gui_tick on_input),\
    --app MAP --app-version 0.1))
# js8_task's stack against the library's deepest (setting it up is over 9 KB,
# a decode about 15): it was 8 KB once and hung at the start (2026-12-25).
# Core's slice_error_fail, a panic, calls itself: only its own frame counted
# The LOG key's callbacks and its card's (apps/kit/kit_qso.c), which LVGL
# calls by pointers: the deepest of them on top of the gui task's deepest
JS8_CARD := on_log,on_save,on_call,note_gone,log_watch
JS8_STOP = `$(NM) $(OUT)/apps/JS8.elf | grep -o "_R[^ ]*slice_error_fail[_a-z]*" | sort -u | paste -sd,`
$(OUT)/apps/JS8.BIN: LDLIBS := $(call sbx_lib,JS8) -Wl,--no-warn-mismatch $(LDLIBS)
# What it lends must hold the largest speed's receiver and the JSC dictionary
# together, without the bytes after BOOT.BIN, which it may not get. The LOG
# card, its call entry and the tasks' stacks are in the program, not in this.
$(eval $(call image,apps/JS8.BIN,$(sort $(call objs,$(JS8_SRC))),apps/kit/app.ld,0x20010400,\
    @python3 ../tools/app_room.py $(NM) $(OUT)/apps/JS8.elf --need app/js8_rx.h:JS8_RX_MOST+app/js8_dict.h:JS8_DICT_BYTES+app/js8_dict.h:JS8_DICT_EDGES --no-gap && \
     python3 ../tools/stage_mem.py $(NM) $(STAGE_MEM_H) --app $(OUT)/apps/JS8.elf && \
     $(call app_stacks,JS8,gui_build gui_tick on_input) && \
     python3 ../tools/stack_depth.py $(OBJDUMP) $(OUT)/apps/JS8.elf gui_task apps/kit/app_kit.c:APP_KIT_GUI_STACK 3072 \
       --deep refr_obj=16$(comma)value=33 --via $(JS8_CARD) && \
     python3 ../tools/stack_depth.py $(OBJDUMP) $(OUT)/apps/JS8.elf js8_task apps/js8/js8_app.c:STACK \
       4096 --via push12k$(comma)js8_dict_read --stop $(JS8_STOP) && \
     python3 ../tools/stack_depth.py $(OBJDUMP) $(OUT)/apps/JS8.elf kit_tx_task apps/kit/kit_tx.h:KIT_TX_STACK \
       2048 --via sbx_js8_frames$(comma)sbx_js8_tones --stop $(JS8_STOP),\
    --app JS8 --app-version 0.1 --app-tx))
# FREEDV.BIN: its heap is its own (.bss): nothing more needed from the spans; its
# modem task's stack against the deepest codec2 goes (the receiver's and
# transmitter's callbacks are called through dv_fdv)
FDV_VIA := fdv_rx_start,fdv_rx_samples,fdv_tx_start,fdv_tx_sample,fdv_tx_stop,pcm_in,on_text
# codec2's functions with a frame sized at run time (a variable-length
# array, sized by the mode: no static bound), found in FREEDV.elf by
# stack_depth.py ("sizes its frame at run time"), not from codec2's
# source: their own fixed frame counted, the arrays not. Hence 16 KB
# wanted left over, not 2 KB; "fdv" on the console says what was used
FDV_VLA := ofdm_generate_preamble,gp_interleave_bits,freedv_comprx,freedv_bits_to_speech,freedv_comp_short_rx_ofdm,freedv_comptx
# codec2 is C with maths: libm's functions, not the library's hard-float ones
# of the same names, so it links a copy of the library with those renamed
SBX_MODES_FDV := $(OUT)/apps/sbx_modes_fdv.a
$(SBX_MODES_FDV): $(wildcard $(SBX_MODES_LIB)) ../tools/c_math.py
	@mkdir -p $(dir $@)
	python3 ../tools/c_math.py --rename $(NM) $(OBJCOPY) $(SBX_MODES_LIB) $@
$(OUT)/apps/FREEDV.BIN: $(SBX_MODES_FDV)
$(OUT)/apps/FREEDV.BIN: LDLIBS := $(SBX_MODES_FDV) -Wl,--no-warn-mismatch $(LIBM) $(LDLIBS)
$(eval $(call image,apps/FREEDV.BIN,$(sort $(call objs,$(FREEDV_SRC))),apps/kit/app.ld,0x20010400,\
    @python3 ../tools/app_room.py $(NM) $(OUT)/apps/FREEDV.elf --need 0 && \
     python3 ../tools/stage_mem.py $(NM) $(STAGE_MEM_H) --app $(OUT)/apps/FREEDV.elf && \
     $(call app_stacks,FREEDV,gui_build gui_tick input) && \
     python3 ../tools/stack_depth.py $(OBJDUMP) $(OUT)/apps/FREEDV.elf fdv_task apps/freedv/fdv_run.h:FDV_STACK \
       16384 --via $(FDV_VIA) --stop $(FDV_VLA),\
    --app FREEDV --app-version 0.1 --app-tx))
# CWSKIM.BIN: the skimmer's 64 KB and its alerts' few in its own .bss. Its
# spectrum's median (Rust core's select_nth_unstable) recurses, each time on
# a ninth of the bins: six deep would be half a million of them
$(OUT)/apps/CWSKIM.BIN: LDLIBS := $(call sbx_lib,CWSKIM) -Wl,--no-warn-mismatch $(LDLIBS)
$(eval $(call image,apps/CWSKIM.BIN,$(sort $(call objs,$(CWSKIM_SRC))),apps/kit/app.ld,0x20010400,\
    @python3 ../tools/app_room.py $(NM) $(OUT)/apps/CWSKIM.elf --need 0 && \
     python3 ../tools/stage_mem.py $(NM) $(STAGE_MEM_H) --app $(OUT)/apps/CWSKIM.elf && \
     $(call app_stacks,CWSKIM,gui_build gui_tick,skim_task apps/cwskim/cwskim_app.c:SKIM_STACK 8192 --via skim_run_audio --deep ~median_of_medians=6),\
    --app CWSKIM --app-version 0.1))
# NWRSAME.BIN: the SAME / EAS receiver's state is the library's own .bss
# (about 4 KB), not the stack; its task only drains the queue, so a small
# stack. Receive only (no --app-tx)
$(OUT)/apps/NWRSAME.BIN: LDLIBS := $(SBX_MODES_LIB) -Wl,--no-warn-mismatch $(LDLIBS)
$(eval $(call image,apps/NWRSAME.BIN,$(call objs,$(NWRSAME_SRC)),apps/kit/app.ld,0x20010400,\
    @python3 ../tools/app_room.py $(NM) $(OUT)/apps/NWRSAME.elf --need 0 && \
     python3 ../tools/stage_mem.py $(NM) $(STAGE_MEM_H) --app $(OUT)/apps/NWRSAME.elf && \
     $(call app_stacks,NWRSAME,gui_build gui_tick,same_task apps/nwrsame/nwrsame_app.c:SAME_STACK 4096 --via same_run_audio),\
    --app NWRSAME --app-version 0.1))
# ALE.BIN: the 2G ALE receiver's ~1.7 KB state in the app's own .bss (lent
# to the library). Receive only, so no --app-tx; its task on 8192 words
# ("ale" says what was never used)
$(OUT)/apps/ALE.BIN: LDLIBS := $(SBX_MODES_LIB) -Wl,--no-warn-mismatch $(LDLIBS)
$(eval $(call image,apps/ALE.BIN,$(call objs,$(ALE_SRC)),apps/kit/app.ld,0x20010400,\
    @python3 ../tools/app_room.py $(NM) $(OUT)/apps/ALE.elf --need 0 && \
     python3 ../tools/stage_mem.py $(NM) $(STAGE_MEM_H) --app $(OUT)/apps/ALE.elf && \
     $(call app_stacks,ALE,gui_build gui_tick,ale_task apps/ale/ale_app.c:ALE_STACK 8192 --via ale_run_audio),\
    --app ALE --app-version 0.1))
# WEFAX.BIN: the receiver's 62 KB lent from the app's .bss, the chart's rows
# (WEFAX_ROWS x WEFAX_VIEW_W, 547 KB) and the screen's picture there too;
# its task's stack as CWSKIM's ("wefax" says what was never used)
# wefax_task's stack: the receiver is built on it (about 60 KB) before it goes
# to its work area; it was 16 KB once (found 2026-12-25)
$(OUT)/apps/WEFAX.BIN: LDLIBS := $(call sbx_lib,WEFAX) -Wl,--no-warn-mismatch $(LDLIBS)
$(eval $(call image,apps/WEFAX.BIN,$(call objs,$(WEFAX_SRC)),apps/kit/app.ld,0x20010400,\
    @python3 ../tools/app_room.py $(NM) $(OUT)/apps/WEFAX.elf --need 0 && \
     python3 ../tools/stage_mem.py $(NM) $(STAGE_MEM_H) --app $(OUT)/apps/WEFAX.elf && \
     $(call app_stacks,WEFAX,gui_build gui_tick) && \
     python3 ../tools/stack_depth.py $(OBJDUMP) $(OUT)/apps/WEFAX.elf wefax_task apps/wefax/wefax_app.c:WEFAX_STACK \
       8192 --via wefax_run_audio,\
    --app WEFAX --app-version 0.1))
# JT9.BIN: the JT9 receiver in the library's shared work area in its .bss;
# the decoder's task on 160 KB (weak_app.c WEAK_STACK). The build
# fails if MSK144 or FST4W (our own codes, which decode no real signal)
# were linked in
# The LOG key's callbacks and its card's, and TEXT's, as JS8's above (a text
# field's insert_handler once below itself, as STACK_CHECK has it)
JT9_CARD := jt9_key,on_text,on_save,on_call,note_gone,log_watch
$(OUT)/apps/JT9.BIN: LDLIBS := $(call sbx_lib,JT9) -Wl,--no-warn-mismatch $(LDLIBS)
$(eval $(call image,apps/JT9.BIN,$(sort $(call objs,$(WEAK_SRC))),apps/kit/app.ld,0x20010400,\
    @python3 ../tools/app_room.py $(NM) $(OUT)/apps/JT9.elf --need 0 && \
     ! $(NM) $(OUT)/apps/JT9.elf | grep -E ' sbx_(msk144|fst4w)_' && \
     python3 ../tools/stage_mem.py $(NM) $(STAGE_MEM_H) --app $(OUT)/apps/JT9.elf && \
     $(call app_stacks,JT9,gui_build gui_tick on_input,weak_task apps/weak/weak_app.c:WEAK_STACK 32768 --via weak_run_audio) && \
     python3 ../tools/stack_depth.py $(OBJDUMP) $(OUT)/apps/JT9.elf gui_task apps/kit/app_kit.c:APP_KIT_GUI_STACK 3072 \
       --deep refr_obj=16$(comma)value=33$(comma)insert_handler=2 --via $(JT9_CARD) && \
     python3 ../tools/stack_depth.py $(OBJDUMP) $(OUT)/apps/JT9.elf kit_tx_task apps/kit/kit_tx.h:KIT_TX_STACK \
       2048 --via sbx_jt9_tx_start$(comma)sbx_jt9_tx_next,\
    --app JT9 --app-version 0.2 --app-tx))
# the page apps, each the same way: --app-tx for the ones that ask for a transmission.
# Their C may have maths (SAT, FOX): libm's, by the renamed library as FREEDV's
# Every page's build, update and closed too, which the kit's gui task calls
# by app_def's pointers: its stack is ShackBox's gui task's
# Each task of the app too: its own (NAME_STACK), and the kit's that sends
# (NAME_TXLIB: what its modes run of the library there) or listens to the
# discriminator (NAME_DISC)
define page_calls
page_calls_$(1) := $(or $($(1)_CALLS),$(shell echo $(1)_ui | tr A-Z a-z | sed 's/.*/&_build,&_update,&_closed/'))
page_stacks_$(1) := $(if $($(1)_STACK),$(subst $(space),;,$(strip $($(1)_STACK)))) \
    $(if $(filter apps/kit/kit_tx.c,$($(1)_PAGE)),kit_tx_task;apps/kit/kit_tx.h:KIT_TX_STACK;2048;--via;$($(1)_TXLIB)) \
    $(if $(filter apps/kit/kit_wifi.c,$($(1)_PAGE)),wifi_task;8192;2048) \
    $(if $(filter apps/kit/kit_disc.c,$($(1)_PAGE)),kit_disc_task;apps/kit/kit_disc.h:KIT_DISC_STACK;2048;--via;$($(1)_DISC))
endef
$(foreach a,$(PAGE_APPS) $(TX_PAGE_APPS) $(TEMPLATE_APPS),$(eval $(call page_calls,$(a))))
define page_app
$(OUT)/apps/$(1).BIN: $$(SBX_MODES_FDV)
$(OUT)/apps/$(1).BIN: LDLIBS := $$(SBX_MODES_FDV) -Wl,--no-warn-mismatch $$(LIBM) $$(LDLIBS)
$$(eval $$(call image,apps/$(1).BIN,$$(sort $$(call objs,$$($(1)_PAGE) $$(PAGE_KIT))),apps/kit/app.ld,0x20010400,\
    @python3 ../tools/app_room.py $$(NM) $$(OUT)/apps/$(1).elf --need 0 && \
     python3 ../tools/stage_mem.py $$(NM) $$(STAGE_MEM_H) --app $$(OUT)/apps/$(1).elf && \
     $$(foreach s,$$(page_stacks_$(1)),python3 ../tools/stack_depth.py $$(OBJDUMP) $$(OUT)/apps/$(1).elf $$(subst ;, ,$$s) &&) \
     $$(call kit_dsp,$(1)) && \
      python3 ../tools/stack_depth.py $$(OBJDUMP) $$(OUT)/apps/$(1).elf gui_task apps/kit/app_kit_big.c:APP_KIT_GUI_STACK 3072 \
      --call $$(page_calls_$(1)) --deep refr_obj=16$$(comma)value=33,\
    --app $(1) --app-version 0.1$(if $(filter $(1),$(TX_PAGE_APPS)), --app-tx)))
endef
$(foreach a,$(PAGE_APPS) $(TX_PAGE_APPS) $(TEMPLATE_APPS),$(eval $(call page_app,$(a))))
# The SDK (tools/make_sdk.py, docs/SDK_PLAN.md): its kit's objects, a page
# app's but receive only (app_kit_sdk.c), and the parts only the SDK has;
# "sdk-kit" builds and lists them, "sdk-flags" the compiler's flags
SDK_KIT := apps/kit/app_kit_sdk.c apps/kit/kit_file.c apps/kit/kit_listen.c apps/kit/kit_task.c app/dig_half.c \
           $(filter-out apps/kit/app_kit_big.c,$(PAGE_KIT))
sdk-kit: $(sort $(call objs,$(SDK_KIT)))
	@echo SDK_KIT $^
sdk-flags:
	@echo SDK_CFLAGS $(CFLAGS)
.PHONY: sdk-kit sdk-flags
# XARA.BIN's "xara bench" on the PC, for comparison (docs/XARA_APP.md): the
# host library (SBX_MODES_HOST_LIB, below), the same noise
xara-bench-pc: $(OUT)/test/xara_bench_pc
$(OUT)/test/xara_bench_pc: tests/xara_bench_pc.c
	@mkdir -p $(dir $@)
	$(HOSTCC) -O2 -Wall -Wextra -Iinclude $< $(SBX_MODES_HOST_LIB) -lm -lpthread -ldl -o $@
# shackbox-modes (MIT; docs/INTEGRATION.md there): FT8 and APRS receive, built
# hard-float with integers and pointers only across, so the softfp
# objects here link with it once ld is told not to mind the tag (its
# default, SBX_MODES_LIB, is set above XARA.BIN's link)
$(OUT)/app/APP.BIN: LDLIBS := $(SBX_MODES_LIB) -Wl,--no-warn-mismatch $(APP_LIBM) $(LDLIBS)
# The room left in the 6 MB under the MMU table (rtos/app.ld), printed
# each build; the build fails under RAM_MARGIN bytes, so that a merge that
# eats it up shows at once. Then the heap's part in BOOT.BIN's megabyte
# (rtos/heap.c): the build fails if the BOOT.BIN built here ends past it, or
# if its start no longer reads back as rtos/boot_gap.c reads it
RAM_MARGIN := 32768
# every task's stack (each xTaskCreate's size) against the deepest it can
# go, with 2 kB for the context a switch or an interrupt saves on it
# (tools/stack_depth.py --all): NAVTEX's receiver (an app now, apps/pages.mk
# NAVTEX_STACK) and AIS's, built on the stack, overflowed the dig and ais tasks (2026-12-19). The dig task's
# decoders' callbacks on top; LVGL draws objects inside objects (refr_obj,
# taken 16 deep) and lib/json.c nests up to its MAX_DEPTH 32. The dsp task
# (the radio) calls by pointer: radio_tx_check and radio_tx_dv at a key-up,
# Terminal's radio_net_poll and radio_net_ptt, an AUDIO mode's samples, a
# code plug channel's left(), its color code sent and those decoded. The
# settings saved (the remote and power tasks) call settings_card: to_card().
# Every call through a pointer, in every task, is in tools/stack_calls.txt (one
# that is not fails the build): the remote task's card_ready and card_poll were
# in no list, and the online update's planner, built on their stack, overflowed
# it (2026-12-25). LVGL's text box puts a text in itself once more at most
# (insert_handler)
DSP_VIA := menu_ui_tx_missing,cp_tune_sends,cp_tune_sends_cc,left,dvf_dmr_codes,nt_poll,ptt_edge,na_radio_poll,na_ptt_edge,vmem_up32,vmem_send_pcm
STACK_CHECK := --all . 2048 --via dig_task=cw_text --via dsp_task=$(DSP_VIA) --via remote_task=to_card --via power_task=to_card --calls ../tools/stack_calls.txt --deep refr_obj=16,value=33,insert_handler=2
# the web pages APP.BIN must serve whole (tools/web_gz.py check; their .gz below)
WEB_GZ_CHECK := web_page=wifi/web_page.html hotspot_page=wifi/hotspot_page.html bbs_page=wifi/bbs_page.html \
                kbd_page=wifi/kbd_page.html station_page=wifi/station_page.html \
                hamclock_page=wifi/hamclock_page.html hamclock_js=wifi/hamclock.js
$(eval $(call image,app/APP.BIN,$(call objs,$(APP_SRC)),$(APP_LINK),$(APP_LOAD),\
    @python3 ../tools/ram_margin.py $(NM) $(OUT)/app/APP.elf $(RAM_MARGIN) && \
     python3 ../tools/boot_gap.py $(NM) $(OUT)/BOOT.elf $(OUT)/BOOT.raw $(OUT)/app/APP.elf && \
     python3 ../tools/stage_mem.py $(NM) $(STAGE_MEM_H) $(OUT)/app/APP.elf $(OUT)/BOOT.BIN --margin $(RAM_MARGIN) && \
     python3 ../tools/web_gz.py check $(NM) $(OUT)/app/APP.elf $(WEB_GZ_CHECK) && \
     python3 ../tools/stack_depth.py $(OBJDUMP) $(OUT)/app/APP.elf $(STACK_CHECK)$(if $(filter 1,$(FREEDV)),, && \
     python3 ../tools/fdv_absent.py $(NM) $(OUT)/app/APP.elf)))
$(OUT)/app/APP.BIN: $(OUT)/BOOT.BIN

# -Os, for room in RAM (the code is in the 6 MB with everything else),
# where speed does not count: the pages and the menus, LVGL's widgets
# and themes, CW's keying (a poll every 10 ms), and the Bluetooth module's
# driver and frames (77 kbaud, a frame at a time; -Os keeps 2 KB of the
# room its search and pairing took), and the Wi-Fi task's own wifi.c (its
# joins, scans and requests; nwp.c, the SPI link, stays -O2: 1.3 KB kept for
# the power save rows, #127). -O2 stays for what runs for every sample or every frame: the
# drivers, the receivers and the per-sample feeds, the DSP and its scopes,
# the vocoders and the modes, LVGL's drawing and core, FreeRTOS and lib;
# and for remote/, whose objects BOOT.BIN links too (BOOT.BIN as it was).
APP_HOT := app/main.c app/ft8_rx.c app/ft8_slot.c app/ft8_tx.c app/gen_tx.c app/wspr_rx.c \
           app/wspr_slot.c app/dig_rx.c app/psk_dec.c app/aprs_rx.c app/hell_rx.c app/hell_strip.c app/rec.c \
           app/sstv_rx.c app/sstv_pic.c app/sstv_pd.c app/home.c app/audio_ui.c app/af_scope.c app/audio_spec.c \
           app/dtmf_det.c app/refcal.c app/voc_cmd.c \
           app/pic.c app/autoid_rx.c apps/sat/sat_sgp4.c \
           app/replay_buf.c app/replay.c app/olivia_rx.c
SIZE_OPT := $(filter-out $(APP_HOT),$(filter app/%.c,$(APP_SRC))) \
            $(filter-out ui/scope%,$(filter ui/%.c,$(GUI))) \
            $(filter $(LVGL)/src/widgets/% $(LVGL)/src/themes/%,$(GUI)) \
            drivers/cw_key.c drivers/bt.c drivers/bt_frames.c wifi/wifi.c
$(call objs,$(SIZE_OPT)): CFLAGS += -Os
# the console's inputs (moved out of app/ui_cmd.c, -Os there): -Os as before
$(OUT)/obj/lib/ui_inject.o: CFLAGS += -Os
# others' code as it is, without our warnings
$(OUT)/obj/third_party/%.o: CFLAGS += -w
# the host driver's headers, with our porting/user.h before TI's tree
$(call objs,$(WIFI) apps/kit/kit_wifi.c wifi/cert_web.c): CFLAGS += -Iwifi/port -I$(SIMPLELINK)
# the root certificates' table (6 kB) in every program with the Wi-Fi task;
# written to the module and used only with SET > WLAN Set > Root certificates ON
$(OUT)/obj/wifi/wifi_roots.o: CFLAGS += -DWIFI_ROOTS_EMBED
# the port saves the VFP registers of tasks that ask for it
$(OUT)/obj/$(PORT)/port.o: CFLAGS += -mfloat-abi=softfp -mfpu=vfpv3-d16
# The VFP for the vocoders: the soft-float calling convention, as the rest
# of the program (which does not touch the VFP), and no fused or contracted
# multiply-adds, so that the results are those of the PC
# (tests/voc_bench_pc.c). Their tasks call portTASK_USES_FLOATING_POINT().
FPU_CFLAGS := -mfloat-abi=softfp -mfpu=neon -ffp-contract=off -fsingle-precision-constant -Ivocoder
$(patsubst %,$(OUT)/obj/%.o,$(basename $(VOCODER) $(MODES) $(filter modes/%,$(FDV_SRC))) app/voc_cmd app/refcal app/psk_dec app/hs_xcode app/hs_fm app/hs_fm_out): CFLAGS += $(FPU_CFLAGS) -Imodes
# The satellite orbits (MENU > FIELD > SAT) in double on the VFP, called
# only from the sat task (sat_trk.c), which calls portTASK_USES_FLOATING_POINT().
# vfpv3-d16: the registers the port saves. Not FPU_CFLAGS: its
# -fsingle-precision-constant would cut the constants to float.
SAT_FP_CFLAGS := -mfloat-abi=softfp -mfpu=vfpv3-d16 -ffp-contract=off
$(OUT)/obj/apps/sat/sat_math.o $(OUT)/obj/apps/sat/sat_sgp4.o $(OUT)/obj/apps/sat/sat_look.o: CFLAGS += $(SAT_FP_CFLAGS)
$(OUT)/obj/app/rtty_tx.o $(OUT)/obj/app/hell_tx.o $(OUT)/obj/app/ft8_tx.o $(OUT)/obj/app/wspr_tx.o $(OUT)/obj/app/sstv_tx.o $(OUT)/obj/app/olivia_tx.o $(OUT)/obj/app/js8_tx.o: CFLAGS += -Imodes
$(OUT)/obj/app/gen_tx.o $(OUT)/obj/app/pkt_link.o: CFLAGS += -Imodes
$(OUT)/obj/app/dvmode_ui.o $(OUT)/obj/app/cp_tune.o $(OUT)/obj/app/main.o: CFLAGS += -Imodes
# the scanner reads the P25, DMR and NXDN decoders' counters (what a signal is)
$(OUT)/obj/app/scanner_ui.o $(OUT)/obj/app/scanner_found.o $(OUT)/obj/app/dv_look.o: CFLAGS += -Imodes
# SET > DV My Station > TX Message: dstar.h (DSTAR_TX_MSG_MAX, dstar_tx_msg_of)
$(OUT)/obj/app/menu_ui.o: CFLAGS += -Imodes
$(OUT)/obj/apps/pocsag/pocsag_rx.o: CFLAGS += -Imodes
$(OUT)/obj/apps/ais/ais_rx.o: CFLAGS += -Imodes
$(OUT)/obj/apps/dpmr/dpmr_rx.o: CFLAGS += -Imodes
$(OUT)/obj/apps/p25trunk/p25t_run.o: CFLAGS += -Imodes
$(OUT)/obj/apps/packet/packet_rx.o: CFLAGS += -Imodes
$(OUT)/obj/app/dextra.o $(OUT)/obj/app/m17net.o $(OUT)/obj/app/hs_frame.o $(OUT)/obj/app/hotspot.o $(OUT)/obj/app/hs_air.o $(OUT)/obj/app/hs_relay.o: CFLAGS += -Imodes
# hotspot.c: hs_xcode.h's state sizes (vocoder/ types only; it runs no vocoder code)
$(OUT)/obj/app/hotspot.o: CFLAGS += -Ivocoder
# hs_refl.c, hs_net.c: a P25 or NXDN reflector's frames to and from the radio's own (the codecs' frame layer)
$(OUT)/obj/app/hs_refl.o: CFLAGS += -Ivocoder
$(OUT)/obj/app/hs_net.o: CFLAGS += -Imodes -Ivocoder
$(OUT)/obj/app/dr_ui.o: CFLAGS += -Imodes  # hs_air.h's dv_feed.h (hs_air_own_header, #109 A6)
$(OUT)/obj/app/hotspot_ui.o $(OUT)/obj/app/hs_live_ui.o: CFLAGS += -Imodes  # hs_air.h's dv_feed.h (HSA_*: why a call was not on the air)
$(OUT)/obj/app/stn_own.o: CFLAGS += -Imodes    # the same: hotspot_tx_unlocked
# Network Terminal (app/nt.h): the encoders' runner in the voc task with the
# vocoders' flags; the rest (the radio task's filter among them) without
$(OUT)/obj/app/nt_enc.o: CFLAGS += $(FPU_CFLAGS) -Imodes
$(OUT)/obj/app/nt_tx.o $(OUT)/obj/app/nt.o: CFLAGS += -Imodes -Ivocoder
# codec2 in float on the VFP too; with only 700D, 700E and 1600 (and what
# they share) built in. -ffast-math: without it every complex product is
# a call to __mulsc3 (700D out of sync took 156 ms a 160 ms block).
# __EMBEDDED__ everywhere, as the SM1000 builds it (codec2's structures
# must agree): only 700D's and 700E's LDPC tables, the codebooks const, no
# scatter or eye data in the modem's statistics, LDPC 10 iterations at
# most, and its dot products ours (modes/fdv_neon.c, for CMSIS-DSP's).
C2_CFLAGS := -O3 -ffast-math -mfloat-abi=softfp -mfpu=neon -w -I$(C2) -I$(C2_GEN) \
             -DFREEDV_MODE_EN_DEFAULT=0 -DFREEDV_MODE_700D_EN=1 -DFREEDV_MODE_700E_EN=1 \
             -DFREEDV_MODE_1600_EN=1 -DGIT_HASH='"$(CODEC2_TAG)"' -D__EMBEDDED__
$(call objs,$(CODEC2_SRC)): CFLAGS += $(C2_CFLAGS)
$(call objs,$(CODEC2_SRC)): $(C2_GEN)/codec2/version.h
$(OUT)/obj/modes/fdv.o $(OUT)/obj/modes/fdv_neon.o: CFLAGS += -I$(C2) -I$(C2_GEN) -D__EMBEDDED__
$(OUT)/obj/modes/fdv.o: $(C2_GEN)/codec2/version.h

$(C2_GEN)/codec2/version.h:
	@mkdir -p $(dir $@)
	printf '#define CODEC2_VERSION_MAJOR 1\n#define CODEC2_VERSION_MINOR 3\n#define CODEC2_VERSION "$(CODEC2_TAG)"\n' > $@
$(C2_GEN)/generate_codebook: $(C2)/generate_codebook.c
	@mkdir -p $(dir $@)
	cc -O1 -w $< -lm -o $@
C2_BOOK_codebook               := lsp_cb $(patsubst %,lsp%.txt,1 2 3 4 5 6 7 8 9 10)
C2_BOOK_codebookd              := lsp_cbd $(patsubst %,dlsp%.txt,1 2 3 4 5 6 7 8 9 10)
C2_BOOK_codebookjmv            := lsp_cbjmv lspjmv1.txt lspjmv2.txt lspjmv3.txt
C2_BOOK_codebookge             := ge_cb gecb.txt
C2_BOOK_codebooknewamp1        := newamp1vq_cb train_120_1.txt train_120_2.txt
C2_BOOK_codebooknewamp1_energy := newamp1_energy_cb newamp1_energy_q.txt
.SECONDARY: $(C2_BOOK_C)                # made once, kept
$(C2_GEN)/%.c: $(C2_GEN)/generate_codebook
	cd $(C2)/codebook && $(abspath $<) $(C2_BOOK_$*) > $(abspath $@)

$(OUT)/obj/rtos/start.o: CFLAGS += -mfloat-abi=softfp -mfpu=neon
$(OUT)/obj/$(PORT)/portASM.o: CFLAGS += -mfloat-abi=softfp -mfpu=neon

$(OUT)/obj/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(OUT)/obj/%.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# host tests (docs/card.md, Tests): each tests/test_NAME.c with the stubs
# and lib.c, built with the host's gcc and run in build/test; our lib's
# names kept apart from the C library's; no format checks, as uint32_t is
# unsigned long on ARM (%lu) and unsigned int here
HOSTCC ?= gcc
TESTS := inflate wspr_hop lib log boot_gap app_image apps web_enc voc_bench log_card nwp nwp_pass flags wdt sd divsi3 fat settings upgrade txreview_cp tx_open touch sublink dials keys json scope3d scope_scale memory scan ft8_slot audio_spec others display meters sd_text dig_text dig_half dig_tune aprs_view station mpad passband conn apo timeset af_scope recfile dv_filter dv_cs rpt dv_set dtmf picfile pic dextra dvstream hotspot_json hs_core hbp m17net ysfnet hs_frame hs_pos hs_set hs_auto hs_multi hs_nets hs_pass udp_peer hs_tune bbs_msg bbs_mon bbs_json hell_strip sstv_pic sstv_pd sstv_modes sstv_fade ft8_view ft8_list maiden dtmf_det home_cfg home_seq http_req mqtt_pkt ssb_tx codec_detect dsp_load tx_guard tx_guard_jp tx_enable radio_region rx800 radio_band radio_band800 wspr_slot dsp_files wspr_rx dig_rx hell_rx sstv_rx aprs_rx scope_view scope_look sun world_map prefix world_st ft8_bg fpga_choice dv_area eebackup menu_nav dmm_line dmm_stat console transfer navtex_msg navtex_rx tz autoid psk_dec dprs dstar_pos rx_filt filpreset sat_sgp4 sat_list sat_sky page_mem log_all pack pack_card sd_layout lang lang_card card_packs pota pota_spot pota_card scout replay fox_log fox_card chirp_csv chirp_file scanner acars_msg acars_rx dpmr_rx ais_msg ais_rx pocsag_msg pocsag_rx lang_font civ usb_desc uac_rate usb_audio fpga_link dsb_isb ssb_rx web_ptt kmem dr aprs_note vmem rptdir track themes theme_card contest contest_card rtty_tx hell_tx aprs_tx gen_tx sweep_tx tuner wspr_tx ft8_tx sstv_tx psk_tx ssb_comp cw_key emg rptdir_sim rptdir_lib route_sim meter_draw fd_net fd_net_sim hc_feed hc_card sdcard refcal wl_text tcp_stream wl_run wlgw_run dv_tx dv_tx_air dv_send olivia_tx js8_tx tx_auto pkt_csma pkt_auto bbs_cmd pkt_link aprs_timer pkt_cfg guard audio_pair splash start_why batt_low voice_set dig_cfg dig_cfg2 tci tci_server board recover leave morse flash_wait web_kbd bt_frames usb_pkt usb_pass layout_mem cfg_file preset wx pskrep nfm_meter macro_set p25_trunk wfm_deemph nb nr tpf rxf rx_filter mon heard https_get wx_fetch cubesat packet_mon input dsc_msg p25net nxdnnet qso_time qso_ntp udp_ntp qso_log qso_entry
# test_nfm_distortion: the FM receiver's THD+N and its channel filter's
# noise bandwidth (dsp/nfm.c, #included)
TESTS += nfm_distortion
# test_setup_wiz: the first-run setup wizard's rules (app/setup_wiz.c), its
# NARROWER key on tx_guard's own answers and SET > Function's row (menu_nav.c)
TESTS += setup_wiz
# test_cw_coach: the CW page's COACH: what it reads in the decoded text, its advice
TESTS += cw_coach
export TEST_SRC_cw_coach := app/cw_coach.c app/cw_fix.c
# test_cw_fix: a bad fist's words put right for the coach
TESTS += cw_fix
export TEST_SRC_cw_fix := app/cw_coach.c
TESTS += charger
TESTS += charge_off
export TEST_SRC_charger := drivers/tx_guard.c
export TEST_SRC_leave := drivers/tx_guard.c drivers/tx_leave.c
# test_sleep: SET > Function's power save rules (app/sleep.c, #127): dim, sleep,
# waking, never while transmitting, the modules off on the battery; and
# no name on the way to the transmitter in the sleep code
TESTS += sleep
# test_battery_est: the firmware glue that feeds the runtime estimator
# (crates/battery, sbx_batt_*) from the charger and reads back a time-left
# verdict (app/battery_est.c, #86): a number only when the data is good
# enough, none on external power (it #includes the .c; the host library,
# set below, gives the estimator, so TEST_SRC_battery_est is with the
# other := lines after SBX_MODES_HOST_LIB)
TESTS += battery_est
# test_web_mic: the web microphone glue (app/web_mic.c, docs/WEB_MIC_DV.md)
# is transport only: it forwards signed packets to shackbox-modes behind
# the web PTT gate, counts them, and never keys or asks to transmit
TESTS += web_mic
# test_emg_send: the EMERGENCY page's forms-over-packet and APRS-beacon
# pieces (app/emg_send.c, RC1 job 08), BUILT CLOSED: the master gate
# EMG_SEND_ENABLED is 0, it keys nothing and calls no transmit path; the
# test checks that, the beacon-comment sanitising/clamping, the form line
# splitter and the peer-call check. It #includes the .c (no TEST_SRC); the
# file is not in APP_SRC until the page is wired (Bruce's yes, the safety
# review; docs/cloud/rc1-08-emergency-send.md)
TESTS += emg_send
# test_needed: the needed-flags module (app/needed.c) over the library's PC
# build: a prepared log, each list's letter and shape for a set of stations,
# 60 m and the repeater/hotspot path all "-", the grey-scale test, a stale
# store as "not indexed", the memory freed when off, the sound rules, and
# the English and Japanese text for every reason. No library: it says so.
TESTS += needed
# test_dxcc: a call's entity, zone and continent (app/dxcc.c), and where it says it is not sure
TESTS += dxcc
export TEST_SRC_flags := app/flags.c app/flags_tab.c app/dxcc.c app/dxcc_tab.c app/prefix.c app/prefix_tab.c app/prefix_name.c app/ft8_view.c ui/lanes.c app/ft8_slot.c -fsanitize=address,undefined -fno-sanitize-recover=all
export TEST_SRC_dxcc := app/dxcc.c app/dxcc_tab.c -fsanitize=address,undefined -fno-sanitize-recover=all
# test_needed_who: the state and entity from the saved online records (app/needed_who.c)
TESTS += needed_who
export TEST_SRC_needed_who := app/dxcc.c app/dxcc_tab.c -I../../crates/shackbox-ffi/include
# test_needed_card: the card owner (app/needed_card.c) over a fake card -- a
# re-logged and a deleted contact rebuilt into the store (newest revision,
# deletion left out), NEEDED.BIN saved then loaded, a stale store rebuilt.
TESTS += needed_card
export TEST_SRC_nfm_distortion := dsp/tonesq.c
# test_wwv_app: WWV.BIN's work (apps/wwv/wwv_rx.c): the kit's AM audio rung
# and pushed to shackbox-modes' WWV/WWVH time-code decoder, and no request
# to transmit (drivers/tx_guard.c, linked). The decode runs with the
# library's PC build, else WWV_NO_LIB stands the sbx_wwv_* calls in
# (the ring and the receive-only check still run)
TESTS += wwv_app
export TEST_SRC_wwv_app := drivers/tx_guard.c $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DWWV_NO_LIB)
# a test's sources besides its own, lib.c and the stubs: TEST_SRC_name
export TEST_SRC_boot_gap := rtos/boot_gap.c
export TEST_SRC_web_enc := -Iwifi wifi/web_enc.c
export TEST_SRC_web_kbd := app/web_kbd.c -fsanitize=address,undefined -fno-sanitize-recover=all
# test_radio_band: radio_can_tune, the route and the 800 MHz watch
# (drivers/radio_band.c) as the radio builds them, without the 800 MHz
# option (test_radio_band) and with it (test_radio_band800, the same file
# with -DSBX_RX800)
export TEST_SRC_radio_band := drivers/radio_band.c drivers/rx800.c
export TEST_SRC_radio_band800 := -DSBX_RX800 drivers/radio_band.c drivers/rx800.c
# test_nfm_voice: FM's speech high-pass for the speaker (dsp/nfm.c nfm_voice)
TESTS += nfm_voice
# test_dvref_cfg: the on-radio DVRef refresh settings decode (app/dvref_cfg.h,
# job 05, pad_j05): the master OFF by default and on a damaged byte, the
# enabled-list bits with the high bits dropped. Header only; no extra sources.
TESTS += dvref_cfg
# test_capture: SET > Function > Screen Capture's pure parts (app/capture_bmp.c,
# #included): the 24-bit top-down BMP header, the RGB565 -> B,G,R row, the
# SCRNnnnn.BMP name and number. The card glue (app/capture.c) is radio-tested.
TESTS += capture
# test_vm: the microphone's V/M key toggle (app/vm_core.c, #included): the
# VFO saved and a memory recalled, back to the VFO, the channel remembered,
# nothing done when there is no memory. The glue (radio_ui.c) is radio-tested.
TESTS += vm
# test_vfo_ab: VFO A and B (app/vfo_ab.c, #included)
TESTS += vfo_ab
# test_mem_extra: a memory channel's shift, tone and width to and from the
# radio, for the MEMORY page and the V/M key (app/mem_extra.c, #included),
# with the real duplex.c
TESTS += mem_extra
export TEST_SRC_mem_extra := drivers/duplex.c drivers/tx_guard.c drivers/txfreq.c app/dv_cs.c app/dr.c
# test_qso_resolve: winning-non-deleted resolution of the one logbook
# (app/qso_resolve.c), used by AWARDS and the station page when they read
# BOOK\LOG.ADI. The test includes the module directly; no extra sources.
TESTS += qso_resolve
# test_log_browse: LOG.BIN's browse core (apps/log/log_browse.c) over the
# library's ADIF parse: the one logbook resolved, newest-first windowing.
TESTS += log_browse
LOG_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_logj_read' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_log_browse := -Iapps/log \
    $(if $(LOG_HOST_LIB),apps/log/log_browse.c app/qso_resolve.c $(LOG_HOST_LIB) -lpthread -ldl,-DLOG_BROWSE_NO_LIB)
# test_log_search: LOG.BIN's search filter (apps/log/log_search.c)
TESTS += log_search
export TEST_SRC_log_search := -Iapps/log \
    $(if $(LOG_HOST_LIB),apps/log/log_search.c $(LOG_HOST_LIB) -lpthread -ldl,-DLOG_SEARCH_NO_LIB)
# test_log_find: LOG.BIN's card driver (apps/log/log_card.c) with its search
TESTS += log_find
export TEST_SRC_log_find := -Iapps/log -Iapps/kit -Iui \
    $(if $(LOG_HOST_LIB),apps/log/log_search.c apps/log/log_browse.c apps/log/log_edit.c apps/log/log_import.c apps/log/log_tidy.c app/qso_resolve.c $(LOG_HOST_LIB) -lpthread -ldl,-DLOG_SEARCH_NO_LIB)
# test_log_edit: LOG.BIN's edit core (apps/log/log_edit.c): a correction is the
# whole record again at rev+1, a deletion is an APP_SHACKBOX_DEL record
TESTS += log_edit
export TEST_SRC_log_edit := -Iapps/log -Iui \
    $(if $(LOG_HOST_LIB),apps/log/log_edit.c $(LOG_HOST_LIB) -lpthread -ldl,-DLOG_EDIT_NO_LIB)
# test_log_export: the LOG app's export (sbx_logj_export_* over crates/logbook):
# write each format (ADIF/POTA/WWFF/SOTA/TQSL) with a date range and read it back
TESTS += log_export
export TEST_SRC_log_export := \
    $(if $(LOG_HOST_LIB),$(LOG_HOST_LIB) -lpthread -ldl,-DLOG_EXPORT_NO_LIB)
# test_log_import: the LOG app's import dedup (apps/log/log_import.c) keyed by
# sbx_logj_import_key: same file twice adds nothing, 30-minute match, no-time kept
TESTS += log_import
export TEST_SRC_log_import := -Iapps/log \
    $(if $(LOG_HOST_LIB),apps/log/log_import.c $(LOG_HOST_LIB) -lpthread -ldl,-DLOG_IMPORT_NO_LIB)
# test_log_tidy: the pure crash-recovery decision (apps/log/log_tidy.c): for
# every set of the three files present, what leaves LOG.ADI whole, no lib
TESTS += log_tidy
export TEST_SRC_log_tidy := -Iapps/log apps/log/log_tidy.c
# test_log_cut: backup, tidy and recovery (apps/log/log_card.c + log_tidy.c) on
# a real FAT card: a power cut at any tidy step loses no contact (needs the lib)
TESTS += log_cut
export TEST_SRC_log_cut := -Iapps/log -Iapps/kit -Iui \
    $(if $(LOG_HOST_LIB),apps/log/log_search.c apps/log/log_browse.c apps/log/log_edit.c apps/log/log_import.c apps/log/log_tidy.c app/qso_resolve.c $(LOG_HOST_LIB) -lpthread -ldl,-DLOG_CUT_NO_LIB)
export TEST_SRC_nfm_voice := dsp/tonesq.c
# test_dig_half under UBSan: a negative sample shifted left is undefined in C
# (found by the simulator's SAN=1 build, dig_half.c's middle tap)
export TEST_SRC_dig_half := -fsanitize=address,undefined -fno-sanitize-recover=all
# test_fox_log under UBSan: fox_dist/fox_bearing shifted a negative east (or
# north) left, undefined in C (found by the SAN=1 build, tools/test_sim_card_faults.py)
export TEST_SRC_fox_log := -Iapps/fox -fsanitize=address,undefined -fno-sanitize-recover=all
export TEST_SRC_voc_bench := -ffp-contract=off -Ivocoder $(wildcard vocoder/ambe_*.c) vocoder/vmath.c vocoder/voc_bench.c
# test_transfer: the apps' check, for put's APPS\NAME.BIN, and SHA-256 (Icom's files)
export TEST_SRC_transfer := lib/app_image.c app/sha256.c remote/settings_put.c tests/host/private.c
# test_cert_recv: the certificate web upload window and its RAM buffer
TESTS += cert_recv
export TEST_SRC_cert_recv := app/cert_recv.c
# test_cert_logic: the LOG SEND certificate screens' decisions
TESTS += cert_logic
export TEST_SRC_cert_logic := app/cert_logic.c -I../../crates/shackbox-ffi/include
# test_cert_flow: the CERTIFICATES flow (confirm checks, list rows, renewal note)
TESTS += cert_flow
export TEST_SRC_cert_flow := app/cert_flow.c app/cert_logic.c
# test_cert_store: the on-card certificate store policy (add, replace, remove)
TESTS += cert_store
export TEST_SRC_cert_store := app/cert_store.c
# test_logsend_load: the LOG SEND load session wipes every secret on each way
# out, and reads a .p12's fields into a store record (apps/logsend/logsend_load.c)
TESTS += logsend_load
export TEST_SRC_logsend_load := apps/logsend/logsend_load.c app/cert_logic.c
# test_cert_card: that store on a FAT card image: a power cut at every write, the wipe
TESTS += cert_card
export TEST_SRC_cert_card := app/cert_store.c
# test_log_locs: the logbook's station locations (app/log_locs.c)
TESTS += log_locs
export TEST_SRC_log_locs := app/log_locs.c
# test_logsend_flow: LOG SEND's whole LOAD flow with the library's PC build, on
# a card image: the passwords gone on every way out, the dates, the random
# numbers refused, the wipes
TESTS += logsend_flow
LOGSEND_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_tq8_p12_seal' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_logsend_flow := $(if $(LOGSEND_HOST_LIB),-DLV_CONF_INCLUDE_SIMPLE -DTQ8_TESTDATA=$(abspath ../../tools/shackbox-tq8/testdata) -Isim/include -I$(LVGL) -Iui -Itests -Iapp -Iwifi -Iapps/kit -Iapps/logsend -I../../crates/shackbox-ffi/include apps/logsend/logsend_app.c apps/logsend/logsend_loc.c apps/logsend/logsend_web.c apps/logsend/logsend_sendui.c apps/logsend/logsend_svcui.c apps/logsend/logsend_login.c apps/logsend/logsend_rec.c apps/logsend/logsend_run.c apps/logsend/logsend_rows.c apps/logsend/logsend_queue.c apps/logsend/logsend_send.c app/qso_resolve.c app/timeset.c app/sha256.c apps/logsend/logsend_load.c apps/logsend/logsend_tq8.c apps/kit/kit_random.c app/cert_store.c app/cert_store_card.c app/cert_flow.c app/cert_logic.c app/log_locs.c app/log_locs_card.c app/dxcc.c app/dxcc_tab.c fs/fat.c fs/fat_wipe.c fs/sd_paths.c ui/entry.c ui/secret_kbd.c ui/popup.c ui/lang.c ui/str_en.c $(LOGSEND_HOST_LIB) -lpthread -ldl,-DLOGSEND_NO_LIB)
# test_entry: the entry popup's secret kind, with ui/popup.c and stand-ins for
# LVGL (tests/host/lv_stub.h): masked, out of the web's reach, wiped
TESTS += entry
export TEST_SRC_entry := -DLV_CONF_INCLUDE_SIMPLE -Isim/include -I$(LVGL) -Iui -Itests ui/lang.c ui/str_en.c
# test_secret_kbd: the password's own keys (ui/secret_kbd.c), the same way
TESTS += secret_kbd
export TEST_SRC_secret_kbd := -DLV_CONF_INCLUDE_SIMPLE -Isim/include -I$(LVGL) -Iui -Itests ui/entry.c ui/lang.c ui/str_en.c
# test_kit_random: random bytes for a key, good ones or none (apps/kit/kit_random.c, #included)
TESTS += kit_random
export TEST_SRC_kit_random := -Iapps/kit
# test_kit_guard: the date good enough to refuse a certificate by (apps/kit/kit_guard.c, #included)
TESTS += kit_guard
export TEST_SRC_kit_guard := -Iapps/kit -Iapp
# test_logsend_run: LOG SEND's sending from the log to LoTW's answer, on a FAT
# image, with the library's PC build and a server that is not there
# (tests/logsend_card.h): what is held, a power cut at every write, nothing
# twice, no secret on the wire or left in RAM
TESTS += logsend_run
export TEST_SRC_logsend_run := $(if $(LOGSEND_HOST_LIB),-DLV_CONF_INCLUDE_SIMPLE -Isim/include -I$(LVGL) -Iui -DTQ8_TESTDATA=$(abspath ../../tools/shackbox-tq8/testdata) -Itests -Iapp -Iwifi -Iapps/kit -Iapps/logsend -I../../crates/shackbox-ffi/include apps/logsend/logsend_queue.c apps/logsend/logsend_send.c apps/logsend/logsend_login.c apps/logsend/logsend_rec.c apps/logsend/logsend_load.c apps/logsend/logsend_tq8.c apps/logsend/logsend_rows.c app/cert_store.c app/cert_store_card.c app/cert_flow.c app/cert_logic.c app/log_locs.c app/log_locs_card.c app/dxcc.c app/dxcc_tab.c app/qso_resolve.c app/timeset.c app/sha256.c fs/fat_wipe.c $(LOGSEND_HOST_LIB) -lpthread -ldl,-DLOGSEND_NO_LIB)
# test_logsend_rec: LOG SEND's sending to QRZ, eQSL, Club Log, HamQTH and
# Wavelog on a FAT card image to servers that are not there: each contact at
# most once whatever happens, nothing without a switch, a login, a checked
# server or Club Log's key, and no login left anywhere
TESTS += logsend_rec
export TEST_SRC_logsend_rec := $(if $(LOGSEND_HOST_LIB),-DLV_CONF_INCLUDE_SIMPLE  -Isim/include -I$(LVGL) -Iui -DTQ8_TESTDATA=$(abspath ../../tools/shackbox-tq8/testdata) -Itests -Iapp -Iwifi -Iapps/kit -Iapps/logsend -I../../crates/shackbox-ffi/include apps/logsend/logsend_run.c apps/logsend/logsend_queue.c apps/logsend/logsend_send.c apps/logsend/logsend_login.c apps/logsend/logsend_load.c apps/logsend/logsend_tq8.c apps/logsend/logsend_rows.c app/cert_store.c app/cert_store_card.c app/cert_flow.c app/cert_logic.c app/log_locs.c app/log_locs_card.c app/dxcc.c app/dxcc_tab.c app/qso_resolve.c app/timeset.c app/sha256.c fs/fat_wipe.c $(LOGSEND_HOST_LIB) -lpthread -ldl,-DLOGSEND_NO_LIB)
# test_logsend_job: LOG SEND's worker on a stack that is searched when it is
# over, or ended by force: nothing of the opened key is left on it
TESTS += logsend_job
export TEST_SRC_logsend_job := -DLV_CONF_INCLUDE_SIMPLE -Isim/include -I$(LVGL) -Iui -Iapps/logsend -Iapps/kit
# test_logsend_queue: the upload queue's gate and never-sent decision (C4.2),
# the LOG.STA state machine (SENT before / DONE after, a cut leaves SENT), a
# scripted fake server, bad-login stops the service, no secret written
TESTS += logsend_queue
export TEST_SRC_logsend_queue := apps/logsend/logsend_queue.c
# test_logsend_send: the sending side (apps/logsend/logsend_send.c): secrets
# wiped on every way out, each record service's request builder and answer
# reader driven by a fake server, the LOG.STA states a send writes, no secret
# written. -Werror on implicit declarations (the radio compiler is strict)
TESTS += logsend_send
export TEST_SRC_logsend_send := apps/logsend/logsend_send.c apps/logsend/logsend_queue.c -Iwifi -Werror=implicit-function-declaration
# test_web_guard: Host, Origin, the password compare (wifi/web_guard.h)
TESTS += web_guard
# test_md_net: "md" from the network, and while an app holds a secret (remote/debug.c)
TESTS += md_net
export TEST_SRC_md_net := tests/host/private.c
# test_dvdir_card: DV GW SETUP's LIST file (app/dvdir_card.c) on a card image
TESTS += dvdir_card
# test_nets: the NETS app's pure helpers (apps/nets/nets_band.c, nets_view.c,
# nets_clock.c): band, day/band filter, local and UTC time, days text, tune
# mode, clock. The schedule itself is the library's (crates/netfinder).
TESTS += nets
export TEST_SRC_nets := -Iapps/nets -Iapps/kit apps/nets/nets_band.c apps/nets/nets_view.c apps/nets/nets_clock.c
TESTS += net_voice
export TEST_SRC_net_voice := app/hs_pass.c app/sha256.c app/net_voice.c app/dextra.c modes/dstar_core.c modes/crc.c
# test_allstar: the AllStar network node's core (app/allstar.c): the
# ALLSTAR.TXT config, the gate that keeps it off (and never connecting while
# AllStarLink's terms are open), the node-state mapping and the frame size.
# Pure; no library, socket or card.
TESTS += allstar
export TEST_SRC_allstar := app/allstar.c
# test_as_node: the AllStar node that calls out (app/as_node.c) with the real
# IAX2 library, against a far node in memory
TESTS += as_node as_run
export TEST_SRC_as_run := app/allstar.c app/as_link.c lib/dns_msg.c app/nt_mic.c -DAS_TERMS_OK=1 -Iwifi -fsanitize=address,undefined -fno-sanitize-recover=all
# EchoLink: its file and gate; the shared microphone, PTT and loudspeaker
# (one voice network at a time); the node with the real library against a
# made-up directory and station (tests/el_far.h); its task
TESTS += echolink net_audio el_node el_run
export TEST_SRC_echolink := app/echolink.c -fsanitize=address,undefined -fno-sanitize-recover=all
export TEST_SRC_net_audio := app/nt_mic.c -fsanitize=address,undefined -fno-sanitize-recover=all
export TEST_SRC_el_node := app/el_node.c app/echolink.c -I../../crates/shackbox-ffi/include \
    $(SBX_MODES_HOST_LIB) -lpthread -ldl -fsanitize=address,undefined -fno-sanitize-recover=all
export TEST_SRC_el_run := app/el_node.c app/echolink.c app/nt_mic.c -Iwifi -I../../crates/shackbox-ffi/include \
    $(SBX_MODES_HOST_LIB) -lpthread -ldl -fsanitize=address,undefined -fno-sanitize-recover=all
export TEST_SRC_as_node := app/as_node.c app/as_link.c lib/dns_msg.c app/allstar.c -DAS_TERMS_OK=1 -I../../crates/shackbox-ffi/include \
    $(SBX_MODES_HOST_LIB) -lpthread -ldl -fsanitize=address,undefined -fno-sanitize-recover=all
# test_as_link: AllStar's registration, node look-up and link messages
# (app/as_link.c); nothing connects
TESTS += as_link
export TEST_SRC_as_link := app/as_link.c lib/dns_msg.c app/allstar.c -fsanitize=address,undefined -fno-sanitize-recover=all
# test_dns_msg: a DNS question and its answer (lib/dns_msg.c), fuzzed
TESTS += dns_msg
export TEST_SRC_dns_msg := lib/dns_msg.c -fsanitize=address,undefined -fno-sanitize-recover=all
export TEST_SRC_web_guard := -Iwifi wifi/web_guard.c
# test_panel_ctl: the web page's controls (app/panel_ctl.c)
TESTS += panel_ctl
# test_rds_text: what RDS shows of a noisy station (modes/rds.c, #included, #279)
TESTS += rds_text
# test_station_live: the station page's live line (app/station_live.c)
TESTS += station_live
export TEST_SRC_station_live := app/station_live.c
# test_web_sess: the web page's login sessions (wifi/web_sess.c, included
# by the test; it needs the cookie parser and secret compare)
TESTS += web_sess
export TEST_SRC_web_sess := -Iwifi wifi/web_guard.c
export TEST_SRC_psk_dec := app/psk_dec.c vocoder/vmath.c tests/host/psk_gen.c
export TEST_SRC_dig_cfg := app/dig_tune.c app/pota.c
export TEST_SRC_voice_set := app/rx_filter.c app/dig_cfg.c app/dig_tune.c app/pota.c app/mic_eq.c sim/fake_mic_eq.c -I../../crates/shackbox-ffi/include
# test_nwp: the host driver's headers, ours (wifi/port) first
export TEST_SRC_nwp := -Iwifi -Iwifi/port -I$(SIMPLELINK)
# test_nwp_pass: TI's own driver too, the module played by the test
export TEST_SRC_nwp_pass := wifi/nwp_note.c -DNWP_NOTE_TEST $(SL_FILES) -w -Wno-implicit-function-declaration -Iwifi -Iwifi/port -I$(SIMPLELINK)
# test_tcp_stream: the same headers, the module stood in for by the test
export TEST_SRC_tcp_stream := lib/dns_msg.c -Iwifi -Iwifi/port -I$(SIMPLELINK)
# test_wifi_roots: the Wi-Fi module's root-cert provisioning (wifi/wifi_roots.c,
# issue #108) against a stand-in file system; WIFI_ROOTS_EMBED pulls the real
# generated DER table so the shipped roots are checked too
TESTS += wifi_roots
export TEST_SRC_wifi_roots := lib/launch.c lib/launch_cp.c -DWIFI_ROOTS_EMBED -Iwifi -Iwifi/port -I$(SIMPLELINK)
# test_tls_roots: those roots and a TLS connection together (tcp_stream.c on
# wifi_roots.c): what the module is asked, OFF and ON
TESTS += tls_roots
export TEST_SRC_tls_roots := lib/dns_msg.c lib/launch.c lib/launch_cp.c -DWIFI_ROOTS_EMBED -Iwifi -Iwifi/port -I$(SIMPLELINK)
export TEST_SRC_wx_fetch := -Iwifi apps/weather/wx.c app/https_get.c app/http_req.c
# test_wx_radar: WEATHER's radar picture, asked for and unpacked (apps/weather/wx_radar.c)
TESTS += wx_radar
export TEST_SRC_wx_radar := app/inflate.c app/maiden.c
# test_upd_net: the online update's Wi-Fi transport (app/upd_net.c and
# app/https_get.c, included by the test) on a fake module and server
TESTS += upd_net
export TEST_SRC_upd_net := -Iwifi app/http_req.c app/inflate.c
# test_upd_view: what SET > Online Update shows and lets be touched
TESTS += upd_view
export TEST_SRC_upd_view = -Iwifi $(LANG_SRC)
# test_cert_web: LOG SEND's certificate page: who may send a file, and nothing left of one
TESTS += cert_web
export TEST_SRC_cert_web := -Iwifi -Iwifi/port -I$(SIMPLELINK) app/cert_recv.c wifi/web_guard.c wifi/web_sess.c wifi/web_enc.c
export TEST_SRC_tci_server := -Iwifi -Iwifi/port -I$(SIMPLELINK) wifi/tci.c
# shackbox-modes' PC build, next to the ARM library (SBX_MODES_LIB) by
# default: set before the first test that reads it (the := lines below
# are expanded where they stand)
SBX_MODES_HOST_LIB ?= $(patsubst %/armv7a-none-eabihf/release/libshackbox_modes.a,%/release/libshackbox_modes.a,$(SBX_MODES_LIB))
# test_battery_est (above): the estimator from the host library
export TEST_SRC_battery_est := $(SBX_MODES_HOST_LIB) -lpthread -ldl
# test_js8_inbox: the JS8 inbox/relay glue (app/js8_inbox.c) over the real
# sbx_js8_inbox_* in the host library: a note stored and read back, the card
# buffer round trip, a query queueing deliveries, the relay switch off by
# default then on, and the pending queue. It #includes the .c; the library
# gives the inbox. No transmit code is linked (a key-up from it is impossible).
TESTS += js8_inbox
export TEST_SRC_js8_inbox := $(SBX_MODES_HOST_LIB) -lpthread -ldl -I../../crates/shackbox-ffi/include
# test_mic_eq: the transmit microphone EQ glue (app/mic_eq.c, job 13), the
# curve from the host library's sbx_eq_design_mic; neutral names, Flat the
# default and an identity, no preset above 0 dB, and the measured cost
TESTS += mic_eq
export TEST_SRC_mic_eq := -I../../crates/shackbox-ffi/include $(SBX_MODES_HOST_LIB) -lpthread -ldl
# test_wl_run: Winlink's mail and sessions (apps/winlink/wl_run.c) on a card image,
# with the library's PC build (a made-up CMS in a second process), else
# the simulator's stand-in (sessions not tried)
# test_wlgw_run: the gateway list (apps/winlink/wlgw_run.c) on a card image with the
# library's PC build (its reader), else the simulator's stand-in (nothing read)
# test_cp_card: CODEPLUG.BIN on a card image (app/cp_card.c) through the
# library's PC build (its code plug reader; nothing stands in for it: the
# test needs the library) and the Rust golden card file (made-up data)
TESTS += cp_card
# test_cp_call: who is calling, from the code plug (app/cp_call.c), the same way
TESTS += cp_call
export TEST_SRC_cp_call := -DCP_GOLDEN_DIR="$(abspath ../../crates/codeplug/tests/golden)" $(SBX_MODES_HOST_LIB) -lpthread -ldl
# test_cp_list: the CODE PLUG page's lists (app/cp_list.c), the same way
TESTS += cp_list
export TEST_SRC_cp_list := -DCP_GOLDEN_DIR="$(abspath ../../crates/codeplug/tests/golden)" $(SBX_MODES_HOST_LIB) -lpthread -ldl
# test_chan_busy: is a channel free, as far as the receiver can tell
# (drivers/chan_busy.c), for a code plug channel's transmit rule
TESTS += chan_busy
export TEST_SRC_chan_busy := drivers/chan_busy.c
# test_chan_listen: is anybody on the frequency, before a call the radio starts
# by itself (drivers/chan_listen.c, chan_tone.c; #308)
TESTS += chan_listen
export TEST_SRC_chan_listen := drivers/chan_listen.c drivers/chan_tone.c
# test_cp_kit: the code plug channel ShackBox is on, in a card app
# (app/cp_kit.c), through the launch block and the real tx_guard.c
TESTS += cp_kit
export TEST_SRC_cp_kit := app/cp_kit.c app/tx_enable.c lib/launch.c lib/launch_cp.c drivers/tx_guard.c drivers/duplex.c drivers/txfreq.c drivers/tone_sql.c
# test_cp_tune: a code plug channel picked (app/cp_tune.c) through the real
# setters, and tx_guard deciding each key-up after it
TESTS += cp_tune
export TEST_SRC_cp_tune := drivers/tx_guard.c drivers/duplex.c drivers/txfreq.c drivers/tone_sql.c modes/dv_tx.c \
    modes/dv_filter.c app/dv_cs.c app/dr.c app/mic_eq.c -I../../crates/shackbox-ffi/include \
    -DCP_GOLDEN_DIR="$(abspath ../../crates/codeplug/tests/golden)" \
    $(SBX_MODES_HOST_LIB) -lpthread -ldl
# test_cp_pages: the pages that leave a channel by themselves, their own code
# (tests/pages) on that radio; what draws them is not linked
TESTS += cp_pages
export TEST_SRC_cp_pages := $(TEST_SRC_cp_tune) $(wildcard tests/pages/*.c) app/dv_set.c ui/str_en.c -Igui -Iui -I$(LVGL) \
    -DLV_CONF_INCLUDE_SIMPLE -ffunction-sections -fdata-sections -Wl,--gc-sections
export TEST_SRC_cp_card := -DCP_GOLDEN="$(abspath ../../crates/codeplug/tests/golden/own.bin)" $(SBX_MODES_HOST_LIB) -lpthread -ldl
export TEST_SRC_wlgw_run := -Iwifi apps/winlink/wl_cfg.c apps/winlink/wl_http.c apps/winlink/wl_cat.c $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,sim/fake_winlink.c -DWL_FAKE_LIB)
# test_wl_air: Winlink over ARDOP from CONNECT to the closing ID, the radio's own
# files whole with the library's PC build, a gateway in a second process (nothing
# stands in for the library: without its PC build the test is left out)
TESTS += $(if $(wildcard $(SBX_MODES_HOST_LIB)),wl_air)
export TEST_SRC_wl_air := drivers/chan_listen.c drivers/chan_tone.c app/chan_clear.c drivers/passband.c drivers/fm_sql.c -Iwifi -Iui -Itests tests/host/wl_air_radio.c apps/winlink/wl_link_ardop.c apps/winlink/wl_msg.c app/sstv_pic.c drivers/tx_guard.c \
    $(SBX_MODES_HOST_LIB) -lpthread -ldl
export TEST_SRC_wl_run := -Iwifi apps/winlink/wl_msg.c $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,sim/fake_winlink.c -DWL_FAKE_LIB)
# (not FreeDV's: it needs codec2, fetched for the ARM build only)
export TEST_SRC_dv_area := $(filter-out modes/rds.c modes/fdv.c modes/fdv_port.c modes/fdv_neon.c,$(MODES)) app/dr.c tests/host/dstar_lib_host.c \
                           $(addprefix vocoder/,ambe_enc.c ambe_frame.c ambe_parms.c ambe_tables.c \
                               ambe_dstar_tables.c vmath.c imbe_ana.c imbe_ana_tables.c imbe_enc.c \
                               imbe_frame.c imbe_parms.c imbe_tables.c)
export TEST_SRC_dprs := modes/dprs.c modes/crc.c
# test_scanner_found: SCAN's AUTO "found" (app/scanner_found.c) against the decoders as linked for test_dv_area
TESTS += scanner_found
export TEST_SRC_scanner_found := $(TEST_SRC_dv_area) app/scanner_found.c app/scan_look.c drivers/fm_sql.c
# test_dv_look: a scan on digital voice channels, by the decoder (app/dv_look.c, #295), the modes as for test_scanner_found
TESTS += dv_look
export TEST_SRC_dv_look := $(TEST_SRC_scanner_found) app/dv_look.c
# test_card_lists: what lists are on the card (app/card_lists.c)
TESTS += card_lists
# test_ysf_fr: YSF's Voice FR through the modulator and dv_ysf's receiver (ysf_core.c in the test)
TESTS += ysf_fr
export TEST_SRC_ysf_fr := $(filter-out modes/ysf_core.c,$(TEST_SRC_dv_area))
# test_dstar_late: D-STAR late entry when voice bits look like a header's frame sync (modes/dstar_core.c)
export TEST_SRC_dstar_late := modes/dstar_core.c modes/crc.c
TESTS += dstar_late
# test_scanner_auto: SCAN's AUTO "found" counter (app/scanner_found.c) fed
# FM voice and noise (never found) and a real D-STAR / DMR / YSF stream from
# each mode's own encoder (found), the modes linked as in test_dv_area
# test_spin_wait: drivers/spin_wait.h's SPIN_UNTIL against a task switch
# in the middle of a wait (issue #91), and drivers/dsp.c without the old waits
TESTS += spin_wait
TESTS += dv_heard
export TEST_SRC_dv_heard := $(TEST_SRC_dv_area)
TESTS += scanner_auto
export TEST_SRC_scanner_auto := $(TEST_SRC_dv_area) app/scanner_found.c
# test_dv_tx_air: each DV mode sends its TX settings, heard back by its own receiver
export TEST_SRC_dv_tx_air := $(TEST_SRC_dv_area)
TESTS += dv_feed_air
export TEST_SRC_dv_feed_air := $(TEST_SRC_dv_area)
# test_tx_eq: TX EQ's settings, profiles and words
TESTS += tx_eq

# test_xvert: transverters, the card list and the sums
TESTS += xvert
export TEST_SRC_xvert := app/xvert.c
# test_xvert_run: the one in use, with the real tx_guard, SPLIT and duplex
TESTS += xvert_run
export TEST_SRC_xvert_run := app/xvert.c app/xvert_run.c app/tx_enable.c drivers/tx_guard.c drivers/txfreq.c drivers/duplex.c -DXVERT_TX_BENCHED=0
# test_kit_uplink: a satellite's uplink in a card app, with the real tx_guard, SPLIT and tones
TESTS += kit_uplink
export TEST_SRC_kit_uplink := drivers/tx_guard.c drivers/txfreq.c drivers/tone_sql.c
# test_dmr_rpt: a DMR repeater woken up, its slot clock, when we may send
TESTS += dmr_rpt
export TEST_SRC_dmr_rpt := modes/dmr_rpt.c modes/dmr_l2.c modes/crc.c
# test_dmr_rptx: a whole over through a made-up repeater: our timeslot alone
TESTS += dmr_rptx
export TEST_SRC_dmr_rptx = $(TEST_SRC_dmr_priv)
# test_dv_gate: the DSP's carrier off between the bursts (dsp/tx.c, armlink.c)
TESTS += dv_gate
export TEST_SRC_dv_gate := dsp/keyer.c dsp/tonesq.c dsp/cessb.c
# test_dmr_priv: an encrypted DMR call in the radio's receiver (modes/dmr.c,
# #included): no frame of it to the vocoder or the hotspot, whatever is lost
TESTS += dmr_priv
export TEST_SRC_dmr_priv := $(filter-out modes/dmr.c,$(TEST_SRC_dv_area))
# test_dv_send: D-STAR's memory send and auto reply, with tx_guard's own decisions
export TEST_SRC_dv_send := drivers/chan_listen.c drivers/chan_tone.c app/chan_clear.c drivers/passband.c drivers/fm_sql.c drivers/tx_guard.c app/picfile.c
export TEST_SRC_dextra := modes/dstar_core.c modes/crc.c
export TEST_SRC_dvstream := $(TEST_SRC_dextra)
export TEST_SRC_hs_pos := app/world_st.c
TESTS += hs_save hs_live hs_login
export TEST_SRC_hs_login := app/hbp.c app/sha256.c -Iwifi
export TEST_SRC_hs_save := app/hs_save.c app/hs_set.c app/hs_pass.c app/sha256.c app/hs_core.c
export TEST_SRC_hs_live := app/hs_live.c app/hs_save.c app/hs_set.c app/hs_pass.c app/sha256.c app/hs_core.c app/hs_tune.c app/hs_auto.c app/prefix.c app/prefix_tab.c
export TEST_SRC_hs_set := app/hs_pass.c app/sha256.c app/hs_core.c
export TEST_SRC_hs_multi := app/hs_core.c
export TEST_SRC_hs_pass := app/hs_pass.c app/sha256.c app/hs_set.c app/hs_core.c app/net_voice.c app/dextra.c modes/dstar_core.c modes/crc.c
export TEST_SRC_udp_peer := -Itests/host/sl_stub -Iwifi
export TEST_SRC_hs_nets := app/hs_core.c app/hs_multi.c
export TEST_SRC_hs_tune := app/hs_auto.c app/hs_core.c
export TEST_SRC_ysfnet := modes/ysf_core.c modes/crc.c modes/p25_fec.c vocoder/ambe_frame.c vocoder/imbe_frame.c
export TEST_SRC_hs_frame := app/ysfnet.c modes/dmr_l2.c modes/m17_core.c modes/dstar_core.c $(TEST_SRC_ysfnet)
# Network Terminal mode (docs/NET_TERMINAL.md): its decisions and the PTT's way
TESTS += nt_core
export TEST_SRC_nt_core := app/hs_core.c
# ... its voice frames into each network's packets, read back by each parser
TESTS += nt_tx
export TEST_SRC_nt_tx := $(TEST_SRC_hs_frame) app/hbp.c app/sha256.c app/m17net.c app/dextra.c
# the hotspot's RF -> network relay (docs/HOTSPOT_FULL.md): an RF call's
# events through the tap's ring into each network's packets, read back
TESTS += hs_relay
export TEST_SRC_hs_relay := $(TEST_SRC_nt_tx) app/hs_refl.c
# a console command and its voc task job (app/voc_wait.c): a late end answers no later command
TESTS += voc_wait
export TEST_SRC_voc_wait := app/voc_wait.c
# D-STAR's AMBE 3600x2400 against a DVSI chip's measured pitch codes and prediction (tests/test_voc_dstar.c)
TESTS += voc_dstar
export TEST_SRC_voc_dstar := -ffp-contract=off -Ivocoder $(wildcard vocoder/ambe_*.c) vocoder/vmath.c
# vocoder/vsimd.h's lanes against the plain C, to the last bit
TESTS += voc_simd
export TEST_SRC_voc_simd := -ffp-contract=off -Ivocoder vocoder/ambe_parms.c vocoder/ambe_tables.c vocoder/ambe_dstar_tables.c vocoder/ambe_frame.c vocoder/vmath.c
# the reflector host list (REFLECT.CSV, app/refl_list.c): lines, lookups, the host picked
TESTS += refl_list
export TEST_SRC_refl_list := app/refl_list.c
# Icom's D-STAR pictures out of a call's data (app/dvpic.c), the files read back by the viewer's own decoder
TESTS += dvpic
export TEST_SRC_dvpic := app/picfile.c app/dvpic.c -DLV_CONF_SKIP -DLV_USE_TJPGD=1 $(LVGL)/src/libs/tjpgd/tjpgd.c
# DV GW SETUP's LIST page, the pure part (app/dvdir_pick.c): the kinds per NET, a pick as typed
TESTS += dvdir_pick
export TEST_SRC_dvdir_pick := app/hs_pass.c app/sha256.c app/dvdir_pick.c app/hs_set.c app/hs_core.c app/dextra.c modes/dstar_core.c modes/crc.c
TESTS += hs_air
export TEST_SRC_hs_core := app/hs_refl.c vocoder/imbe_frame.c
export TEST_SRC_hs_air := app/hs_refl.c vocoder/imbe_frame.c
# the hotspot's transcoder (hs_xcode.c, docs/HOTSPOT.md): every pair of
# codecs on a made-up voice, lost frames, the memory and the CPU guard, and
# calls through the tap, the relay and the network -> RF path
TESTS += hs_fm
export TEST_SRC_hs_fm := app/hs_fm.c
TESTS += hs_fm_out play_ahead
export TEST_SRC_hs_fm_out := app/hs_refl.c vocoder/imbe_frame.c -lm
TESTS += hs_xcode
export TEST_SRC_hs_xcode := -ffp-contract=off -DHS_XC_BENCH=1 $(wildcard vocoder/ambe_*.c) vocoder/vmath.c vocoder/c2dec.c \
    vocoder/imbe_dec.c vocoder/imbe_frame.c vocoder/imbe_parms.c vocoder/imbe_tables.c vocoder/imbe_enc.c \
    vocoder/imbe_ana.c vocoder/imbe_ana_tables.c modes/c2enc.c modes/dsp_math.c app/ysfnet.c modes/dmr_l2.c \
    modes/m17_core.c modes/dstar_core.c modes/ysf_core.c modes/crc.c modes/p25_fec.c app/hs_frame.c app/nt_tx.c \
    app/hbp.c app/sha256.c app/m17net.c app/dextra.c app/hs_core.c app/hs_relay.c app/hs_refl.c app/hs_fm.c app/hs_fm_out.c app/hs_air.c app/hs_xcode.c
# ... the microphone to 8 kHz and through each network's encoder
TESTS += nt_mic
export TEST_SRC_nt_mic := -ffp-contract=off -Ivocoder $(wildcard vocoder/ambe_*.c) vocoder/vmath.c modes/c2enc.c \
    modes/dsp_math.c vocoder/c2dec.c
# Network Terminal end to end: real UDP on 127.0.0.1 against fake servers
TESTS += nt_net
export TEST_SRC_nt_net := app/hs_pass.c -ffp-contract=off app/ysfnet.c modes/dmr_l2.c modes/m17_core.c modes/dstar_core.c \
    modes/ysf_core.c modes/crc.c modes/p25_fec.c vocoder/imbe_frame.c app/hbp.c app/sha256.c app/m17net.c \
    app/dextra.c app/dvstream.c app/hs_core.c app/hs_frame.c app/hs_set.c app/nt_core.c app/nt_tx.c \
    app/nt_mic.c app/nt_enc.c $(wildcard vocoder/ambe_*.c) vocoder/vmath.c modes/c2enc.c modes/dsp_math.c \
    vocoder/c2dec.c app/p25net.c app/nxdnnet.c app/hs_refl.c \
    $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DHSN_NO_LIB)
# test_dv_lab: the whole DV GW / hotspot chain end to end over a real UDP
# socket (tests/host/udp_peer_host.c, udp_peer.h) to a SEPARATE process,
# tools/dv_lab.py, for every network: link, a call heard, packet loss /
# dup / reorder / delay, RF -> network relay, and NET VOICE routing
# (docs/DV_LAB.md). Needs shackbox-modes' PC build (P25 / NXDN) and python3.
TESTS += dv_lab
export TEST_SRC_dv_lab := app/hs_pass.c -ffp-contract=off -DDV_LAB_PY="$(abspath ../tools/dv_lab.py)" \
    app/ysfnet.c modes/dmr_l2.c modes/m17_core.c modes/dstar_core.c modes/ysf_core.c modes/crc.c \
    modes/p25_fec.c vocoder/imbe_frame.c app/hbp.c app/sha256.c app/m17net.c app/dextra.c app/dvstream.c \
    app/hs_core.c app/hs_frame.c app/hs_set.c app/nt_core.c app/nt_tx.c app/nt_mic.c app/nt_enc.c \
    $(wildcard vocoder/ambe_*.c) vocoder/vmath.c modes/c2enc.c modes/dsp_math.c vocoder/c2dec.c \
    app/p25net.c app/nxdnnet.c app/hs_relay.c app/hs_refl.c app/net_voice.c tests/host/udp_peer_host.c \
    vocoder/imbe_dec.c vocoder/imbe_parms.c vocoder/imbe_tables.c vocoder/imbe_enc.c vocoder/imbe_ana.c \
    vocoder/imbe_ana_tables.c \
    $(SBX_MODES_HOST_LIB) -lpthread -ldl
# test_hs_e2e: the hotspot's own task (app/hotspot.c, #included) and all it
# runs, against the same lab: RF MODE AUTO, two and three networks at once,
# conversion, a link lost, every way off (docs/HOTSPOT_AUTO.md)
TESTS += hs_e2e
export TEST_SRC_hs_e2e := drivers/chan_listen.c drivers/chan_tone.c app/chan_clear.c drivers/passband.c drivers/fm_sql.c app/hs_pass.c -ffp-contract=off -DDV_LAB_PY="$(abspath ../tools/dv_lab.py)" tests/host/hs_net_unit.c \
    app/ysfnet.c modes/dmr_l2.c modes/m17_core.c modes/dstar_core.c modes/ysf_core.c modes/crc.c \
    modes/p25_fec.c app/hbp.c app/sha256.c app/m17net.c app/dextra.c app/dvstream.c app/refl_list.c \
    app/hs_core.c app/hs_frame.c app/hs_set.c app/hs_auto.c app/hs_multi.c app/hs_nets.c app/hs_tune.c \
    app/hs_relay.c app/hs_refl.c app/hs_air.c app/hs_xcode.c app/hs_fm.c app/hs_fm_out.c app/hotspot_json.c app/nt_core.c app/nt_tx.c app/nt_enc.c \
    app/p25net.c app/nxdnnet.c app/station.c $(wildcard vocoder/ambe_*.c) vocoder/vmath.c \
    vocoder/imbe_dec.c vocoder/imbe_frame.c vocoder/imbe_parms.c vocoder/imbe_tables.c vocoder/imbe_enc.c \
    vocoder/imbe_ana.c vocoder/imbe_ana_tables.c modes/c2enc.c modes/dsp_math.c vocoder/c2dec.c \
    tests/host/udp_peer_host.c $(SBX_MODES_HOST_LIB) -lpthread -ldl


# test_card_check: the SD card's start-up check (app/card_check.c), read
# only, on made-up genuine and fake cards, with shackbox-modes' cardcheck
# (its PC build: the FAT32 boot sector and the probe ladder are the library's)
TESTS += card_check
export TEST_SRC_card_check := app/card_check.c $(SBX_MODES_HOST_LIB) -lpthread -ldl

# test_p25net / test_nxdnnet: the P25 and NXDN reflector link shims
# (app/p25net.c, app/nxdnnet.c) over the Rust sessions (sbx_p25_*,
# sbx_nxdn_*). They link shackbox-modes' PC build; without it the test is
# skipped (-DHSN_NO_LIB) rather than failing a build that has no library.
export TEST_SRC_p25net := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DHSN_NO_LIB)
export TEST_SRC_nxdnnet := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DHSN_NO_LIB)
# test_hs_refl: a P25 / NXDN reflector's call gathered and its IMBE frames
# (app/hs_refl.c), on published records. test_refl_net: the same through
# hs_net.c with the library's parsers (without the PC build: skipped)
TESTS += hs_refl refl_net
export TEST_SRC_hs_refl := -ffp-contract=off -Ivocoder vocoder/imbe_dec.c vocoder/imbe_frame.c vocoder/imbe_parms.c \
    vocoder/imbe_tables.c vocoder/vmath.c
export TEST_SRC_refl_net := app/hs_pass.c app/hs_refl.c app/hs_relay.c app/hs_air.c app/hs_core.c app/hs_set.c app/nt_tx.c app/p25net.c app/nxdnnet.c \
    $(TEST_SRC_hs_frame) app/hs_frame.c app/hbp.c app/sha256.c app/m17net.c app/dextra.c \
    $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DHSN_NO_LIB)
# test_dmr_net: an encrypted DMR call from a network (app/hs_net.c, #included):
# not a frame of it to the speaker or to RF, whatever is lost of it
TESTS += dmr_net
export TEST_SRC_dmr_net := $(TEST_SRC_refl_net)

# test_bug_report: SET > SD Card > Bug report (app/bug_report.c, bug_card.c)
# with shackbox-modes' bugreport (its PC build), the file on a card image
TESTS += bug_report
# test_sys_check: SET > System Check's lines (app/sys_check.c)
TESTS += sys_check
export TEST_SRC_sys_check := -fsanitize=address,undefined
export TEST_SRC_bug_report := app/bug_report.c fs/fat.c fs/sd_paths.c $(SBX_MODES_HOST_LIB) -lpthread -ldl

# test_band_cmd: the console's "band NAME|FREQ" (app/band_cmd.c), the
# dashboard's band buttons: refused while transmitting
TESTS += band_cmd
export TEST_SRC_band_cmd := app/band_cmd.c

# test_launch: the launch block's records (lib/launch.c), its bounds checked
TESTS += launch
export TEST_SRC_launch := lib/launch.c lib/launch_cp.c -fsanitize=address,undefined -fno-sanitize-recover=all
# test_launch_tx: no block turns Transmit ON or raises a power, with the
# real tx_guard, tx_enable, apps.c and the kit's side
TESTS += launch_tx
# test_tx_start: a start with Transmit remembered ON: every settings byte,
# every keying source, held lines, the release's FPGA design
TESTS += tx_start
export TEST_SRC_tx_start := app/fpga_choice.c app/sha256.c
# test_fpga_choice, test_settings, test_dsp_files: the release's FPGA design is known by its SHA-256
export TEST_SRC_fpga_choice := app/sha256.c
export TEST_SRC_settings := app/call_alert.c app/sha256.c remote/settings_put.c app/tuner.c
# app/fpga_start.c with an FPGA that takes neither, either or both images
TESTS += fpga_start
export TEST_SRC_upgrade := app/sha256.c
export TEST_SRC_dsp_files := drivers/tx_guard.c app/sha256.c
# test_lang_base: ShackBox's own words, the card apps' left out
TESTS += lang_base
export TEST_SRC_lang_base := -Iui
# test_template: the app to copy (apps/template): its work, and no request to transmit
TESTS += template
export TEST_SRC_template := drivers/tx_guard.c
# test_messages: MESSAGES.BIN's helpers (apps/messages/msg_form.c: kind, label,
# names, the draft file) and, with shackbox-modes' PC build, a round trip
# through the message-text library (shackbox_traffic.h); tx_guard linked,
# never asked. Without the library only the pure helpers run.
TESTS += messages
MSG_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_ics213_build' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_messages := -Iapps/messages drivers/tx_guard.c \
    $(if $(MSG_HOST_LIB),$(MSG_HOST_LIB) -lpthread -ldl,-DMSG_NO_LIB)
# test_psk_run, test_rtty_dec: PSK.BIN's and RTTY.BIN's receivers in their task
TESTS += psk_run rtty_dec olivia_run
export TEST_SRC_psk_run := app/psk_dec.c vocoder/vmath.c drivers/tx_guard.c
export TEST_SRC_rtty_dec := drivers/tx_guard.c
export TEST_SRC_olivia_run := drivers/tx_guard.c
# test_navtex_dec: NAVTEX.BIN's decoder and its task (apps/navtex, apps/rxkit/dig_app.c)
TESTS += navtex_dec
export TEST_SRC_navtex_dec := drivers/tx_guard.c
# test_kit_tx: a FREQ mode's signal sent in an app (apps/kit/kit_tx.c, #included)
TESTS += kit_tx
export TEST_SRC_kit_tx := -Iapps/kit -Imodes
# test_kit_keys: EXIT leaves an app that does not take it (apps/kit/kit_keys.h)
TESTS += kit_keys
export TEST_SRC_kit_keys := -Iapps/kit
# test_kit_knob: the AF/RF-SQL knob in every card app (apps/kit/kit_knob.c, #included)
TESTS += kit_knob
export TEST_SRC_kit_knob := -Iapps/kit
# test_kit_disc: the discriminator to a receive-only app, every keying refused (apps/kit/kit_disc.c, #included)
TESTS += kit_disc
export TEST_SRC_kit_disc := drivers/tx_guard.c -Iapps/kit -Imodes
# test_kit_voice: AMBE+2 frames to the speaker in a card app, as ShackBox's vocoder task plays them (apps/kit/kit_voice.c, #included)
TESTS += kit_voice
export TEST_SRC_kit_voice := -ffp-contract=off -Iapps/kit -Imodes -Ivocoder vocoder/ambe_enc.c $(KIT_VOICE_SRC)
# test_kit_tune: the digital modes' usual frequencies and MAIN on their pages (apps/kit/kit_tune.c)
TESTS += kit_tune
export TEST_SRC_kit_tune := -DSIM -DLV_CONF_INCLUDE_SIMPLE -Isim/include -I$(LVGL) -Iapps/kit apps/kit/kit_tune.c
# test_kit_scan: a card app's channels scanned (apps/kit/kit_scan.c)
TESTS += kit_scan
export TEST_SRC_kit_scan := -Iapps/kit apps/kit/kit_scan.c
# test_wefax_st: WEFAX's stations (apps/wefax/wefax_st.c)
TESTS += wefax_st
export TEST_SRC_wefax_st := -Iapps/wefax apps/wefax/wefax_st.c
# test_kit_radio: the radio kit (apps/kit/kit_radio.c, #included)
TESTS += kit_radio
export TEST_SRC_kit_radio := -DSIM -DLV_CONF_INCLUDE_SIMPLE -Isim/include -I$(LVGL) -Iapps/kit
# the SDK's own parts of the kit (docs/SDK_PLAN.md): an app's files, a receiver's task
TESTS += kit_file kit_listen kit_task
export TEST_SRC_kit_file := $(TEST_SRC_kit_radio)
export TEST_SRC_kit_listen := $(TEST_SRC_kit_radio)
export TEST_SRC_kit_task := $(TEST_SRC_kit_radio)
# test_kit_batt: a card app's low battery warning and switch-off (apps/kit/kit_batt.c, #included; #296)
TESTS += kit_batt
# test_kit_status: a card app's status bar battery and Wi-Fi (apps/kit/kit_status.c, #included)
TESTS += kit_status
export TEST_SRC_kit_status := -DSIM -DLV_CONF_INCLUDE_SIMPLE -Isim/include -I$(LVGL) -Iapps/kit -Iui
# test_app_cmd: the console's "app" (app/app_cmd.c), its words to a launch block
TESTS += app_cmd
export TEST_SRC_app_cmd := app/band_cmd.c lib/launch.c lib/launch_cp.c lib/app_image.c
# test_mesh: MESHCORE.BIN's files and link (apps/meshcore) with the library's PC
# build and a made-up board
TESTS += mesh
MESH_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_mesh_work_init' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_mesh := $(if $(MESH_HOST_LIB),-Iapps/meshcore -Iapps/dxc -Iwifi $(MESH_HOST_LIB) -lpthread -ldl,-DMESH_NO_LIB)
# test_dxc_cfg: the DX CLUSTER app's DXC.TXT settings (apps/dxc/dxc_cfg.c,
# #included): parsing, the host guard and the writer
TESTS += dxc_cfg
# test_park_near: NEAREST's list reader (app/park_near.c) and WWFF's
# references (app/pota.c); test_dxc_act: parks among the cluster's spots,
# and SPOT ME's line (apps/dxc/dxc_act.c)
TESTS += park_near dxc_act
export TEST_SRC_park_near := app/dv_cs.c -fsanitize=address,undefined
export TEST_SRC_dxc_act := -fsanitize=address,undefined
# test_ui_inject: the console's and the web page's inputs as the panel's
# (lib/ui_inject.c, #included), shared by APP.BIN and the card apps
TESTS += ui_inject
# test_kit_ui: the console's "ui" in a card app (apps/kit/kit_ui.c,
# #included): an app with views, and (kit_ui_plain) one without
TESTS += kit_ui kit_ui_plain
export TEST_SRC_kit_ui := -DSIM -DLV_CONF_INCLUDE_SIMPLE -Isim/include -I$(LVGL) -Iapps/kit
export TEST_SRC_kit_ui_plain := $(TEST_SRC_kit_ui)

# test_stn_look: a station's facts by one rule (app/stn_look.c): the order
# of the sources, portable calls, the logs in any split
TESTS += stn_look
export TEST_SRC_stn_look := app/maiden.c app/prefix.c app/prefix_tab.c app/prefix_name.c -fsanitize=address,undefined -fno-sanitize-recover=all
# test_stn_text: the station page's rows, each with its source and age, or
# why there is nothing; every reason LOOK UP can have (app/stn_text.c)
TESTS += stn_text
export TEST_SRC_stn_text = app/stn_text.c app/stn_look.c app/maiden.c app/prefix.c app/prefix_tab.c app/prefix_name.c \
                          app/timeset.c app/civil.c sim/fake_lookup.c $(LANG_SRC) -fsanitize=address,undefined -fno-sanitize-recover=all
# test_stn_offer: the name offered while a call is typed (app/stn_offer.c)
TESTS += stn_offer
export TEST_SRC_stn_offer = -DLV_CONF_INCLUDE_SIMPLE -Isim/include -I$(LVGL) app/stn_offer.c app/stn_text.c app/stn_look.c app/maiden.c app/prefix.c app/prefix_tab.c \
                           app/prefix_name.c app/timeset.c app/civil.c sim/fake_lookup.c $(LANG_SRC) \
                           -fsanitize=address,undefined -fno-sanitize-recover=all
# test_kit_station: the station page in a card app (apps/kit/kit_station.c)
TESTS += kit_station
export TEST_SRC_kit_station := -DLV_CONF_INCLUDE_SIMPLE -Isim/include -I$(LVGL) -Iapps/kit -Idrivers apps/kit/kit_station.c app/stn_guard.c
# test_stn_card: the one station look-up (app/stn_card.c, app/stn_cp.c) on a
# card image, with the library's readers from its PC build: LOOKUP.BIN and
# the code plug, a golden one and one of 100,000 made-up people, made here
# the first time (11 MB, some seconds; a PC without cargo does without).
STN_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_cp_person_by_call' && echo $(SBX_MODES_HOST_LIB)))
TESTS += stn_card
BIG_PEOPLE = $(if $(STN_HOST_LIB),$(if $(filter stn_card,$(TESTS)),big=$(abspath $(OUT)/test/people100k.bin); \
    [ -s $$big ] || ! command -v cargo > /dev/null || { cargo run -q --release --manifest-path ../../Cargo.toml \
    -p codeplug --example big_people -- $$big.new 100000 && mv $$big.new $$big; } || true,:),:)
export TEST_SRC_stn_card := $(if $(STN_HOST_LIB),app/stn_look.c app/stn_cp.c app/maiden.c app/prefix.c app/prefix_tab.c \
    app/prefix_name.c app/hs_pos.c app/hs_core.c app/world_st.c app/timeset.c app/qso_resolve.c -DSTN_CODEPLUG \
    -DSTN_GOLDEN="$(abspath ../../crates/codeplug/tests/golden/own.bin)" -DSTN_BIG_DIR="$(abspath $(OUT)/test)" \
    -Itests/stn_cp -I../../crates/shackbox-ffi/include $(STN_HOST_LIB) -lpthread -ldl,-DSTN_NO_LIB)
# test_lookup_view: the LOOKUP popup's lines from the card's cache, on the
# library's PC build, else the simulator's stand-in
TESTS += lookup_view
LOOKUP_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_lookup_cache_find' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_lookup_view := $(if $(LOOKUP_HOST_LIB),$(LOOKUP_HOST_LIB) -lpthread -ldl,sim/fake_lookup.c -DLOOKUP_FAKE_LIB)
# test_moon: the sublunar point (the HamClock app's moon)
TESTS += moon
# test_hc_clock: the HamClock app's UTC, from the hand-over then the GPS
TESTS += hc_clock
export TEST_SRC_hc_clock := app/timeset.c apps/hamclock/hc_clock.c
# test_hc_app: the HamClock app's glue (apps/hamclock/hamclock_app.c) on
# stand-ins for the kit, the card, the GPS and the screen
TESTS += hc_app
export TEST_SRC_hc_app := -DSIM -DLV_CONF_INCLUDE_SIMPLE -Isim/include -I$(LVGL) -Iapps/kit lib/handover.c lib/app_image.c \
    app/heard.c app/world_card.c app/world_map.c app/sun.c app/maiden.c
# test_cwskim: CWSKIM.BIN's skimmer and alerts (apps/cwskim/skim_run.c) on
# the app's receive audio (apps/rxkit/rx_feed.c) with shackbox-modes' own
# skimmer, its PC build, when that build has it; tx_guard linked, never
# asked. Without the library only that it was not run is said.
TESTS += cwskim
SKIM_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_skimalert_feed' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_cwskim := -Iapps/kit -Iapps/rxkit -Iapps/cwskim drivers/tx_guard.c \
    $(if $(SKIM_HOST_LIB),apps/rxkit/rx_feed.c apps/cwskim/skim_run.c $(SKIM_HOST_LIB) -lpthread -ldl,-DCWSKIM_NO_LIB)
# test_nwrsame_app: NWRSAME.BIN's work (apps/nwrsame/same_run.c) on the
# app's receive audio (apps/rxkit/rx_feed.c) with shackbox-modes' own SAME
# receiver, its PC build, when that build has it; tx_guard linked, never
# asked. Without the library only that it was not run is said.
TESTS += nwrsame_app
NWRSAME_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_nwr_init' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_nwrsame_app := -Iapps/kit -Iapps/rxkit -Iapps/nwrsame drivers/tx_guard.c \
    $(if $(NWRSAME_HOST_LIB),apps/rxkit/rx_feed.c apps/nwrsame/same_run.c $(NWRSAME_HOST_LIB) -lpthread -ldl,-DNWRSAME_NO_LIB)
# test_ale_app: ALE.BIN's work (apps/ale/ale_run.c) on 12 kHz ALE audio
# made in the test, with shackbox-modes' own 2G ALE receiver, its PC build,
# when that build has it; tx_guard linked, never asked. Receive only.
TESTS += ale_app
ALE_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_ale_work_init' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_ale_app := -Iapps/ale drivers/tx_guard.c \
    $(if $(ALE_HOST_LIB),apps/ale/ale_run.c $(ALE_HOST_LIB) -lpthread -ldl,-DALE_NO_LIB)
# test_wefax_app: WEFAX.BIN's receiver and its rows (apps/wefax/wefax_run.c)
# on the app's receive audio with shackbox-modes' own WEFAX, its PC build,
# when that build has it; tx_guard linked, never asked
TESTS += wefax_app
WEFAX_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_wefax_work_init' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_wefax_app := -Iapps/rxkit -Iapps/wefax drivers/tx_guard.c \
    $(if $(WEFAX_HOST_LIB),apps/rxkit/rx_feed.c apps/wefax/wefax_run.c $(WEFAX_HOST_LIB) -lpthread -ldl,-DWEFAX_NO_LIB)
# test_weak_app: JT9.BIN's slots and decoder (apps/weak/weak_run.c) on the
# app's receive audio with shackbox-modes' JT9, its PC build, when that
# build has it; JT9 the only mode offered; the app's clock
# (apps/rxkit/rx_clock.c) always; tx_guard linked, never asked.
# test_weak_own: the same with WEAK_OWN_CODES=1 (MSK144 and FST4W, our own
# codes, compiled out of JT9.BIN)
TESTS += weak_app weak_own
WEAK_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_fst4w_finish' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_weak_app := -Iapps/rxkit -Iapps/weak drivers/tx_guard.c apps/rxkit/rx_clock.c app/timeset.c \
    $(if $(WEAK_HOST_LIB),apps/rxkit/rx_feed.c apps/weak/weak_run.c $(WEAK_HOST_LIB) -lpthread -ldl,-DWEAK_NO_LIB)
export TEST_SRC_weak_own := -DWEAK_OWN_CODES=1 $(TEST_SRC_weak_app)
# test_awards_app: AWARDS.BIN's engine (apps/awards/awards_work.c) with the
# library's award tracker and ADIF export; without it the test says so.
TESTS += awards_app
AWARDS_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_awards_add_adif' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_awards_app := -Iapps/awards \
    $(if $(AWARDS_HOST_LIB),apps/awards/awards_work.c app/qso_resolve.c $(AWARDS_HOST_LIB) -lpthread -ldl,-DAWARDS_NO_LIB)
# the needed-flags module links the award-rules engine (sbx_needed_*)
NEEDED_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_needed_evaluate' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_needed := -I../../crates/shackbox-ffi/include app/dxcc.c app/dxcc_tab.c \
    $(if $(NEEDED_HOST_LIB),$(NEEDED_HOST_LIB) -lpthread -ldl,-DNEEDED_NO_LIB)
export TEST_SRC_needed_card := -I../../crates/shackbox-ffi/include app/qso_resolve.c app/dxcc.c app/dxcc_tab.c \
    $(if $(NEEDED_HOST_LIB),$(NEEDED_HOST_LIB) -lpthread -ldl,-DNEEDED_NO_LIB)
# test_qso_needed: the entry card asks the needed engine for the record it will save
TESTS += qso_needed
export TEST_SRC_qso_needed := app/qso_needed.c -Iui -I../../crates/shackbox-ffi/include
# test_hc_stations: STATIONS.CSV into the HamClock app's station list
TESTS += hc_stations
export TEST_SRC_hc_stations := app/maiden.c app/world_st.c app/world_map.c app/sun.c app/hs_pos.c app/hs_core.c app/prefix.c app/prefix_tab.c apps/hamclock/hc_stations.c
# test_world_card: WORLD.MAP into the caller's own buffers (no heap; the
# HamClock app's reader) from a card image: good, missing, cut, flipped,
# too long, a read error, no card
TESTS += world_card
export TEST_SRC_world_card := app/world_card.c app/world_map.c app/sun.c app/maiden.c
# test_play_lead: a transmission's samples made while a page is drawn (drivers/play_lead.h)
TESTS += play_lead
# test_call_log: the RX HISTORY's file on a card image
TESTS += call_log
export TEST_SRC_call_log := fs/fat.c fs/sd_paths.c
# test_call_path: how a heard call came (direct, repeater, network), one rule
# for the RX HISTORY's needed mark and its LOG key
TESTS += call_path
export TEST_SRC_call_path := app/call_path.c app/qso_entry_logic.c

# test_call_alert: is a digital voice call for me, and told of now
# (app/call_alert.c); test_alert_tone: its beep (app/alert_tone.c)
TESTS += call_alert alert_tone
# test_dma_ring: the DSP's stream while a page is drawn (drivers/dma_ring.h)
TESTS += dma_ring
# test_pic_alert: a D-STAR picture coming in, shown and heard (app/pic_alert.c)
TESTS += pic_alert

# test_lang: its fuzzing under the address and undefined-behaviour checks
export TEST_SRC_lang := -fsanitize=address,undefined -fno-sanitize-recover=all
# test_themes: the .THM reader fuzzed under the same checks
export TEST_SRC_themes := -fsanitize=address,undefined -fno-sanitize-recover=all
# test_theme_card: the card part, on a card image
export TEST_SRC_theme_card := -Iui -fsanitize=address,undefined -fno-sanitize-recover=all
# test_pack_card: the pack gate (fs/pack_card.c) on a card image
export TEST_SRC_pack_card := -fsanitize=address,undefined -fno-sanitize-recover=all
# the card's font (ui/lang_font.c) with LVGL's own glyph lookup, nothing
# drawn (tests/host/lang_font_host.c stands in for the rest)
LFONT_SRC := -Igui -Iui -I$(LVGL) -DLV_CONF_INCLUDE_SIMPLE ui/lang_font.c tests/host/lang_font_host.c \
             $(LVGL)/src/font/lv_font.c $(LVGL)/src/font/lv_font_fmt_txt.c $(LVGL)/src/misc/lv_utils.c
export TEST_SRC_lang_card := $(LFONT_SRC) -fsanitize=address,undefined -fno-sanitize-recover=all
export TEST_SRC_lang_font := $(LFONT_SRC) -fsanitize=address,undefined -fno-sanitize-recover=all
# test_card_packs: the font and icon packs loaded at start (app/card_packs.c)
# with the real lfont machinery, on a card image
export TEST_SRC_card_packs := $(LFONT_SRC) -fsanitize=address,undefined -fno-sanitize-recover=all
# test_meter_draw: ui/meter.c's scales drawn on stand-ins for LVGL's
# drawing calls, under the address checker (its tags read within them)
export TEST_SRC_meter_draw := -Igui -Iui -I$(LVGL) -DLV_CONF_INCLUDE_SIMPLE -fsanitize=address,undefined \
    -fno-sanitize-recover=all
# test_preset: MENU > RADIO > PRESETS' decisions on shackbox-modes' presets, its PC
# build when it has them, else the simulator's stand-in (sim/fake_presets.c)
PRESET_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_preset_defaults_in' && echo $(SBX_MODES_HOST_LIB)))
# test_layout_mem: ui/layout.c's parse from the counted heap only while a
# screen is built, on stand-ins for LVGL and the widgets, under the address checker
export TEST_SRC_layout_mem := -Igui -Iui -I$(LVGL) -DLV_CONF_INCLUDE_SIMPLE -fsanitize=address,undefined \
    -fno-sanitize-recover=all
# the screen's words (ui/lang.h), for the tests of files that show some
LANG_SRC := -Iui ui/lang.c ui/str_en.c
# test_dig_ui: the CW, RTTY, PSK and NAVTEX pages' waterfall (app/dig_ui.c,
# #included) on stand-ins for LVGL: a row only for new sound, the note
# when none comes in (#254)
TESTS += dig_ui
export TEST_SRC_dig_ui := -Igui -I$(LVGL) -DLV_CONF_INCLUDE_SIMPLE $(LANG_SRC) app/dig_tune.c app/audio_spec.c
# test_app_tiles: the tiles that are card apps (app/app_tiles.c), the way back
TESTS += app_tiles
export TEST_SRC_app_tiles := app/menu_nav.c drivers/tx_guard.c lib/app_image.c $(LANG_SRC)
export TEST_SRC_scope_view := $(LANG_SRC)
export TEST_SRC_scope_look := $(LANG_SRC) ui/theme_set.c
export TEST_SRC_menu_nav := $(LANG_SRC) drivers/tx_guard.c
# test_wifi_nets: the saved Wi-Fi networks (wifi/wifi_nets.c)
TESTS += wifi_nets
export TEST_SRC_wifi_nets := -Iwifi -Ifs wifi/wifi_nets.c
# test_menu_lay: the operator's own MENU (app/menu_lay.c), its file
TESTS += menu_lay
export TEST_SRC_menu_lay := $(LANG_SRC) app/menu_nav.c drivers/tx_guard.c
export TEST_SRC_setup_wiz := $(LANG_SRC) app/menu_nav.c drivers/tx_guard.c
# test_wx: MENU > MAPS > WEATHER's words on shackbox-modes' weather data, its PC
# build when it has them, else the simulator's stand-in (sim/fake_weather.c)
WX_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_wx_status' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_wx := $(if $(WX_HOST_LIB),$(WX_HOST_LIB) -lpthread -ldl,sim/fake_weather.c -DWX_FAKE_LIB)
# "who heard my call" (app/heard.c): the test includes the projection
# (app/maiden.c, sun.c, world_map.c); the library's query and parser are
# checked when its PC build is there (sbx_heard_due), else HEARD_NO_LIB
# leaves those checks out
HEARD_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_heard_due' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_heard := $(if $(HEARD_HOST_LIB),$(HEARD_HOST_LIB) -lpthread -ldl,-DHEARD_NO_LIB)
# test_net_get: the one HTTPS GET over a checked link (app/net_get.c), on a fake
# Wi-Fi stream; test_lookup_cfg: LOOKUP.TXT; test_heard_run and test_lookup_net:
# the Heard Map's fetch and the station page's LOOK UP whole, with the library's
# PC build, a card image and made-up servers. No test here opens a real socket
TESTS += net_get lookup_cfg heard_run lookup_net
export TEST_SRC_net_get := -Iwifi
export TEST_SRC_heard_run := $(if $(HEARD_HOST_LIB),-Iwifi app/maiden.c app/world_map.c app/sun.c $(HEARD_HOST_LIB) -lpthread -ldl,-DHEARD_NO_LIB)
LOOKUP_NET_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_lookup_work_init' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_lookup_net := $(if $(LOOKUP_NET_LIB),-Iwifi app/stn_look.c app/stn_text.c app/maiden.c app/prefix.c app/prefix_tab.c \
    app/prefix_name.c app/timeset.c app/civil.c $(LANG_SRC) $(LOOKUP_NET_LIB) -lpthread -ldl,-DLOOKUP_NO_LIB)
export TEST_SRC_preset := $(LANG_SRC) drivers/tx_guard.c \
    $(if $(PRESET_HOST_LIB),$(PRESET_HOST_LIB) -lpthread -ldl,sim/fake_presets.c sim/fake_rptdir.c -DPRESET_FAKE_LIB)
export TEST_SRC_dstar_pos := $(TEST_SRC_dv_area)
# test_dstar_msg: D-STAR's TX message in the slow data, heard back by our own receiver (#123)
TESTS += dstar_msg
export TEST_SRC_dstar_msg := $(TEST_SRC_dv_area)
# test_dprs_tx: our own D-PRS line, made, sent in the slow data and heard back by our own receiver (#170)
TESTS += dprs_tx
export TEST_SRC_dprs_tx := $(TEST_SRC_dv_area) app/dprs_tx.c app/dig_cfg2.c
# test_dstar_pic: a picture's data as D-STAR's transmission, heard back whole by our own receiver
TESTS += dstar_pic
export TEST_SRC_dstar_pic := $(TEST_SRC_dv_area) app/picfile.c
export TEST_SRC_scout := app/world_map.c app/sun.c $(LANG_SRC)
export TEST_SRC_replay := $(LANG_SRC)
export TEST_SRC_chirp_csv := $(LANG_SRC) drivers/tone_sql.c app/dv_cs.c
# test_pota_card: POTA's count and dupe check through shackbox-modes'
# activator, its PC build when there (with sbx_pota_park_find), else
# sim/fake_pota.c
POTA_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_pota_park_find' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_pota_card := app/dv_cs.c $(if $(POTA_HOST_LIB),$(POTA_HOST_LIB) -lpthread -ldl,sim/fake_pota.c -DPOTA_FAKE_LIB)
# test_chirp_file: CHIRP.CSV imported through shackbox-modes' reader, its PC
# build when there (with sbx_chirp_feed_in), else sim/fake_chirp.c
CHIRP_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_chirp_feed_in' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_chirp_file := $(LANG_SRC) drivers/tone_sql.c app/dv_cs.c drivers/duplex.c drivers/tx_guard.c $(if $(CHIRP_HOST_LIB),$(CHIRP_HOST_LIB) -lpthread -ldl,sim/fake_chirp.c -DCHIRP_FAKE_LIB)
# test_acars_rx: the decoder's path through shackbox-modes' own ACARS
# decoder, built for this PC (cargo build --release -p shackbox-ffi), next
# to the ARM library by default; without it that part of the test says so
# a new library links again what links it (tools/test_relink.py): here,
# where both are set; none when it is not there (the link says so)
$(OUT)/app/APP.BIN $(OUT)/apps/XARA.BIN $(OUT)/apps/FREEDV.BIN $(PAGE_APPS:%=$(OUT)/apps/%.BIN): $(wildcard $(SBX_MODES_LIB))
# The standalone apps relink when the library they link changes: the whole
# library by default, or their own per-app one under APP_LIBS (sbx_lib). With
# APP_LIBS empty this is the same prerequisite as the line above.
$(foreach a,HAMCLOCK JS8 CWSKIM WEFAX JT9,$(eval $(OUT)/apps/$(a).BIN: $(wildcard $(call sbx_lib,$(a)))))
$(OUT)/test/xara_bench_pc: $(wildcard $(SBX_MODES_HOST_LIB))
export TEST_SRC_acars_rx := app/sstv_pic.c $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DACARS_NO_LIB)
# test_update: the online update's radio side (app/update.c, app/upd_sweep.c,
# app/update_cmd.c, all included by the test) on card images, with the
# library's planner from its PC build (as test_acars_rx); without that build
# the test says it did not run. Manifests signed by tools/upd_testsign.py.
TESTS += update
export TEST_SRC_update := -Iwifi app/http_req.c app/inflate.c $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DUPD_NO_LIB) app/sha256.c
# test_upd_run: the same as the radio runs it: app/upd_run.c's starts, its
# trial of a new version and the page's jobs, over test_update.c's cards
TESTS += upd_run
export TEST_SRC_upd_run := -Iwifi tests/host/upd_run_unit.c app/http_req.c app/inflate.c $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DUPD_NO_LIB) app/sha256.c
# the contest page's logic and its card, with the screen's words (the
# contests' names) and pota.c's band names; test_contest with the host
# build of shackbox-modes (as test_acars_rx), else the simulator's
# stand-in for its contest engine, and says so
export TEST_SRC_contest := app/contest.c app/contest_lib.c app/pota.c $(LANG_SRC) \
    $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,sim/fake_contest.c -DCONTEST_FAKE_LIB)
# test_cw_key: the keyer's timing through shackbox-modes' host build when
# it is there (as test_acars_rx), else the test's stand-in, and says so
export TEST_SRC_cw_key := drivers/tx_guard.c dsp/keyer.c dsp/tonesq.c dsp/cessb.c \
    $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DCW_FAKE_LIB)
# test_keyer: the paddle's elements from dsp/keyer.c itself
TESTS += keyer
export TEST_SRC_keyer := dsp/keyer.c dsp/cwkey.c dsp/fmath.c dsp/filt.c
export TEST_SRC_contest_card := app/contest.c app/pota.c $(LANG_SRC)
# the one whole-radio logbook and its time rule (docs/cloud/b4-log-store.md)
# test_qso_time: the time rule (app/qso_time.c, qso_time_pick): GPS, then
# network time, then the held last-good time for 12 h, else none
export TEST_SRC_qso_time := app/timeset.c tests/host/utc_stub.c
# test_qso_ntp: the network-time (SNTP) policy (app/qso_ntp.c) with canned
# replies: off by default, server from the operator's file, one ask an hour
# rtos/ontime.c takes the answer; host/ntp_host.c: the Wi-Fi chip, a server.
# test_udp_ntp: the same with its exchange (wifi/udp_ntp.c), as the radio runs it.
NTP_TEST := tests/host/ntp_host.c wifi/udp_ntp.c rtos/ontime.c app/timeset.c app/ft8_slot.c app/civil.c \
    -Itests/host/sl_stub -Iwifi -DONTIME_FLOOR=1792000000u $(SBX_MODES_HOST_LIB) -lpthread -ldl
export TEST_SRC_qso_ntp := $(NTP_TEST)
export TEST_SRC_udp_ntp := $(NTP_TEST)
# test_qso_log: the logbook on a FAT image (app/qso_log.c): the only writer,
# 1,000 saves read back, a power cut, the id from the tail, worked-before
export TEST_SRC_qso_log := $(SBX_MODES_HOST_LIB) -lpthread -ldl
# test_emg: emergency mode's logic on shackbox-modes' own emergency
# functions, built for this PC (as test_acars_rx), when that build has
# them; otherwise on the simulator's stand-in (sim/fake_emg.c), and the
# test says which
EMG_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_emg_init' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_emg := $(LANG_SRC) $(if $(EMG_HOST_LIB),$(EMG_HOST_LIB) -lpthread -ldl -DEMG_REAL_LIB,sim/fake_emg.c)
# test_fd_net: MENU > FIELD > FIELD DAY on shackbox-modes' own fdnet with
# its log in lent memory (sbx_fdnet_work_*), its PC build, when that build
# has them; else on the simulator's stand-in, sim/fake_fdnet.c (it says so)
FDNET_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_fdnet_work_size' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_fd_net := $(if $(FDNET_HOST_LIB),$(FDNET_HOST_LIB) -lpthread -ldl -DFDNET_REAL_LIB,-Iwifi sim/fake_fdnet.c)
export TEST_SRC_fd_net_sim := -Iwifi sim/fake_fdnet.c
# test_morse: MENU > CW > MORSE on shackbox-modes' own Morse trainer
# and side tone, its PC build, when that build has them; else on the
# simulator's stand-in, sim/fake_morse.c, for the parts that do not
# depend on it (it says so)
MORSE_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_morse_key_tick' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_morse := $(LANG_SRC) $(if $(MORSE_HOST_LIB),$(MORSE_HOST_LIB) -lpthread -ldl -DMORSE_REAL_LIB,sim/fake_morse.c)
# test_startup_cw: SET > Display > Start-up Morse on the same side tone (as
# test_morse), with tx_guard and the clock's lines (app/timeset.c)
TESTS += startup_cw
export TEST_SRC_startup_cw := $(TEST_SRC_morse) app/timeset.c tests/host/utc_stub.c drivers/tx_guard.c
# test_rtc_rx8803: the clock chip (drivers/rtc_rx8803.c) on a stand-in bus
# test_ontime: UTC for what must be on time (rtos/ontime.c): the GPS's as FT8,
# the satellites and the logbook had it; the PC's time, fresh, old, refused
TESTS += ontime
export TEST_SRC_ontime := app/timeset.c app/ft8_slot.c app/civil.c $(LANG_SRC) -DONTIME_FLOOR=1797897600u
# test_ontime_pass: the PC's time from ShackBox to a card app and back, on
# the log's own clock (rtos/ontime_pass.c, lib/log.c)
TESTS += ontime_pass
export TEST_SRC_ontime_pass := -DONTIME_FLOOR=1797897600u
# test_utc_clock: UTC now and how good (app/utc_clock.c): the GPS, held, the
# chip; what transmits on time or checks a certificate asks the GPS alone
TESTS += rtc_rx8803 utc_clock
export TEST_SRC_utc_clock := app/timeset.c app/ft8_slot.c drivers/rtc_rx8803.c $(LANG_SRC) -DUTC_CLOCK_FLOOR=1797897600u
# and on the stand-in always, whatever library there is (tests/test_morse_sim.c)
TESTS += morse_sim
export TEST_SRC_morse_sim := $(LANG_SRC) sim/fake_morse.c
# test_morse_notx: every view of the page run with tx_guard's own decisions
# linked in and every way into them counted: nothing asked to transmit
TESTS += morse_notx
MORSE_NOTX_WRAP := -Wl,--wrap=tx_guard_may_key,--wrap=tx_guard_keyed,--wrap=tx_guard_ptt,--wrap=tx_guard_auto_reply
MORSE_NOTX_CW := -Wl,--wrap=sbx_cw_send
export TEST_SRC_morse_notx := $(TEST_SRC_morse) drivers/tx_guard.c $(MORSE_NOTX_WRAP) \
    $(if $(MORSE_HOST_LIB),$(MORSE_NOTX_CW))
export TEST_SRC_pocsag_rx := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DPOCSAG_NO_LIB)
export TEST_SRC_ais_rx := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DAIS_NO_LIB)
# test_link_wide: the DSP program's digital receive channel, 12.5 and 20 kHz,
# with AIS through it into the library's decoder (#256)
TESTS += link_wide
export TEST_SRC_link_wide := dsp/filt.c dsp/fmath.c $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DAIS_NO_LIB)
# test_rptdir_sim: the simulator's stand-in for the repeater directory
# (sim/fake_rptdir.c) on a made-up REPEATER.CSV; test_rptdir_lib: the same
# checks on the library's PC build (as test_acars_rx), else the stand-in
export TEST_SRC_rptdir_sim := sim/fake_rptdir.c
# test_route_sim: the simulator's stand-in for the route planner (ROUTE.BIN)
export TEST_SRC_route_sim := sim/fake_route.c
export TEST_SRC_rptdir_lib := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,sim/fake_rptdir.c -DRPTDIR_NO_LIB)
# test_ssb_tx, test_ssb_comp: the SHARC's transmitter (dsp/tx.c) takes
# CW's envelope from upstream's keyer (dsp/keyer.c), its own unit here
export TEST_SRC_ssb_tx := dsp/keyer.c dsp/tonesq.c dsp/cessb.c
export TEST_SRC_ssb_comp := dsp/keyer.c dsp/tonesq.c dsp/cessb.c
# test_fm_tx: FM's peak deviation, the same tx.c (dsp/tx.c's second clamp)
TESTS += fm_tx
export TEST_SRC_fm_tx := dsp/keyer.c dsp/tonesq.c dsp/cessb.c
# test_tuner_run: the TUNE key's carrier (app/tuner_run.c)
TESTS += tuner_run
# test_cessb: controlled-envelope SSB (dsp/cessb.c), the same tx.c
TESTS += cessb
export TEST_SRC_cessb := dsp/keyer.c dsp/tonesq.c
# test_dsb_tx: DSB-SC transmit (#115), the same tx.c in the DSB code (RX_DSB)
TESTS += dsb_tx
export TEST_SRC_dsb_tx := dsp/keyer.c dsp/tonesq.c dsp/cessb.c
# test_fm_sql: FM's noise squelch (#116), nfm.c's reading and drivers/fm_sql.c
TESTS += fm_sql
export TEST_SRC_fm_sql := dsp/tonesq.c
# test_vox: VOX (#118), drivers/vox.c with tx_guard.c (#included)
TESTS += mod_in
export TEST_SRC_mod_in := drivers/mod_in.c
TESTS += vox
# test_vox_lvl: VOX's levels on the SHARC (dsp/voxlvl.c, #included), its 5B word and 2A answer
TESTS += vox_lvl
# test_fm_pre: FM's transmit audio, the 750 us pre-emphasis and high-pass (#117)
TESTS += fm_pre
export TEST_SRC_fm_pre := dsp/keyer.c dsp/tonesq.c dsp/cessb.c
# test_am_meter: the S-meter in AM (dsp/am.c, #included, against CW's and FM's, #276)
TESTS += am_meter
export TEST_SRC_am_meter := dsp/tonesq.c
# test_am_sql: AM's carrier squelch (#288), am.c's reading (#included) and
# drivers/fm_sql.c, on made-up AM; and that "channel busy" is never looser
TESTS += am_sql
export TEST_SRC_am_sql := drivers/fm_sql.c
# FM's tone squelch on the SHARC (dsp/tonesq.c, the 5C word): test_nfm_meter
# runs FM's receiver, which feeds it; test_tone_dsp its CTCSS / DCS / burst
# through tx.c's FM (#included) and nfm.c's receiver (its own unit, with agc.c)
export TEST_SRC_nfm_meter := dsp/tonesq.c
TESTS += tone_dsp
export TEST_SRC_tone_dsp := dsp/keyer.c dsp/tonesq.c dsp/nfm.c dsp/agc.c dsp/cessb.c
# test_memory and test_mpad include memory.c, whose MEMEXT.CSV extras use
# the CTCSS/DCS tables in drivers/tone_sql.c
export TEST_SRC_memory := drivers/tone_sql.c app/dv_cs.c
export TEST_SRC_mpad := drivers/tone_sql.c app/dv_cs.c
# test_tone: the ARM's side (drivers/tone_sql.c), its tables against the SHARC's
TESTS += tone
export TEST_SRC_tone := dsp/tonesq.c dsp/filt.c
# test_gen_tx: the shared transmit path with tx_guard's own decisions
export TEST_SRC_gen_tx := drivers/tx_guard.c
# test_gen_tx_split: gen_tx's checks with SPLIT, dTX and DUP on, against the key-up's (#284)
TESTS += gen_tx_split
export TEST_SRC_gen_tx_split := drivers/tx_guard.c drivers/txfreq.c drivers/duplex.c drivers/radio_band.c drivers/rx800.c drivers/tone_sql.c
# test_duplex: FM/DV repeater duplex, the transmit frequency tx_guard judges (drivers/duplex.c, #included)
TESTS += duplex
export TEST_SRC_duplex := drivers/tx_guard.c
# test_txfreq: dTX (XIT) and SPLIT, the transmit frequency tx_guard judges (drivers/txfreq.c, #included)
TESTS += txfreq
export TEST_SRC_txfreq := drivers/tx_guard.c

# test_bcl: Busy Channel Lockout, only refusing (drivers/tx_guard.c, #included)
TESTS += bcl
# test_fdv_tx: FreeDV's transmit bench lock in tx_guard (#includes tx_guard.c)
TESTS += fdv_tx
# test_fdv_app: FREEDV.BIN's modem task sends and holds only while the PTT
# tx_guard allowed transmits (#includes apps/freedv/fdv_run.c, links tx_guard.c)
TESTS += fdv_app
export TEST_SRC_fdv_app := drivers/tx_guard.c
# test_fdv_text: FreeDV's call text copied whole by the readers (fdv.h fdv_text_copy, #107)
TESTS += fdv_text
# test_fdv_gate: FreeDV's modem open: room first, a back-off after a failure (fdv_gate.h, #107)
TESTS += fdv_gate
# test_tx_cmd: the console's "tx" (remote/dsp_cmd.c, #included) with no
# words reads no argv; the rest it links, stand-ins in the test
TESTS += tx_cmd
# test_wspr_tx: WSPR on the shared path, with shackbox-modes' own
# transmitter when its PC build is there (as test_acars_rx), else a stand-in
# test_psk_tx: PSK on the shared path's AUDIO carrier, with the library's
# modulator when its PC build is there, else a stand-in
# psk_tx: 60 m open, as after its bench check, for the tone's limits there
export TEST_SRC_psk_tx := -DTX_GUARD_60M_CHECKED=1 drivers/tx_guard.c \
    $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DPSK_FAKE_LIB)
# test_sstv_tx: SSTV send, with the library's encoder when its PC build is
# there, else a stand-in
export TEST_SRC_sstv_tx := drivers/tx_guard.c \
    $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DSSTVTX_FAKE_LIB)
# test_ft8_tx: the FT8 page's contacts in FT8 and FT4, with the library's
# sequencer and transmitters when its PC build is there, else a stand-in
export TEST_SRC_ft8_tx := drivers/tx_guard.c app/ft8_slot.c \
    $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DFT8TX_FAKE_LIB)
export TEST_SRC_wspr_tx := drivers/tx_guard.c \
    $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DWSPR_FAKE_LIB)
# test_aprs_tx: the APRS beacon on the shared path, with the library's AFSK
# modulator and receiver when its PC build is there, else a stand-in
export TEST_SRC_aprs_tx := drivers/tx_guard.c app/dig_cfg2.c $(LANG_SRC) \
    $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DAPRS_FAKE_LIB)
# test_hell_tx: FSK Hell on the shared path, with the library's FM Hell
# modulator when its PC build is there, else a stand-in
export TEST_SRC_hell_tx := drivers/tx_guard.c \
    $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DHELL_FAKE_LIB)
# test_bbs_cmd: what callers type and what files on the card hold are not
# to be trusted: with the memory checker
export TEST_SRC_bbs_cmd := -fsanitize=address,undefined -fno-sanitize-recover=all
# test_pkt_link: the packet link and BBS on the shared path, with the
# library's link, modulator and receiver when its PC build is there
export TEST_SRC_pkt_link := drivers/tx_guard.c app/bbs_msg.c app/bbs_mon.c \
    $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DPKT_FAKE_LIB)
# test_olivia_tx: Olivia on the shared path, with the library's transmitter
# (and our receiver reading the line back) when its PC build is there,
# else a stand-in
export TEST_SRC_olivia_tx := drivers/tx_guard.c \
    $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DOLIVIA_FAKE_LIB)
# test_js8_tx: JS8 on the shared path, with the library's frames, tones and
# receiver (reading each frame back) when its PC build is there, else a
# stand-in
export TEST_SRC_js8_tx := drivers/tx_guard.c \
    $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl -lm,-DJS8_FAKE_LIB)
# test_jt9_tx: JT9 on the shared path, with the library's transmitter and
# receiver (reading each message back) when its PC build is there, else a
# stand-in
TESTS += jt9_tx
export TEST_SRC_jt9_tx := -Iapps/weak drivers/tx_guard.c apps/weak/jt9_msg.c \
    $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl -lm,-DJT9_FAKE_LIB)
# test_js8_dict: the JSC dictionary's file into RAM (app/js8_dict.c), and
# JSC text heard with and without it through app/js8_rx.c and the library's
# receiver when its PC build is there
TESTS += js8_dict
export TEST_SRC_js8_dict := $(LANG_SRC) \
    $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl -lm,-DJS8_FAKE_LIB)
export TEST_SRC_rtty_tx := drivers/tx_guard.c \
    $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DRTTY_FAKE_LIB)
# test_hc_feed: the HamClock web page's feed on shackbox-modes' own
# sbx_hamclock_*, its PC build (as test_acars_rx), when that build has
# them; else its own parts alone, and it says so
HC_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_hamclock_json_in' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_hc_feed := -Iwifi app/maiden.c app/timeset.c tests/host/utc_stub.c $(if $(HC_HOST_LIB),$(HC_HOST_LIB) -lpthread -ldl,-DHC_NO_LIB)
# test_hc_card: WORLD.MAP and the SWPC files from a card image
export TEST_SRC_hc_card := -fsanitize=address,undefined -fno-sanitize-recover=all
# test_pskrep: PSKReporter's glue (app/pskrep.c) on shackbox-modes' own
# sbx_psk_rep_*, its PC build, when that build has them; else its parts
# without the library alone, and it says so
PSKREP_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_psk_rep_poll' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_pskrep := app/wspr_slot.c $(if $(PSKREP_HOST_LIB),$(PSKREP_HOST_LIB) -lpthread -ldl,-DPSKREP_NO_LIB)
# test_macro_set: the pages' text macros (app/macro_set.c) on shackbox-modes'
# own PC build when it has the lent macros, else only the parts without it
MACRO_HOST_LIB := $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(shell nm $(SBX_MODES_HOST_LIB) 2>/dev/null | grep -q ' T sbx_macro_work_init' && echo $(SBX_MODES_HOST_LIB)))
export TEST_SRC_macro_set := $(if $(MACRO_HOST_LIB),$(MACRO_HOST_LIB) -lpthread -ldl,-DMACRO_NO_LIB)
TEST_CFLAGS := -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-format -fno-builtin \
               -fno-tree-loop-distribute-patterns \
               -Dmemset=lib_memset -Dmemcpy=lib_memcpy -Dmemmove=lib_memmove \
               -Dmemcmp=lib_memcmp -Dstrlen=lib_strlen \
               -Itests/host -Iinclude -Ilib -Idrivers -Ifs -Iremote -Irtos -Imodes -Ivocoder -Iapp -Iapps/hamclock $(PAGE_INC)
# The tests of the locks need locked modes: every switch 0 there. What
# ships (every switch as its header has it) is test_tx_open's
TX_SWITCHES := $(shell sed -nE 's/^.define ((GEN_TX|DV_SEND|DV_TX)_BENCH_[A-Z0-9]+) .*/\1/p' app/gen_tx.h app/dv_send.h app/hotspot_tx.h modes/dv_tx.h)
TEST_CFLAGS += $(addsuffix =0,$(addprefix -D,$(TX_SWITCHES)))
export TEST_SRC_tx_open := $(addprefix -U,$(TX_SWITCHES)) drivers/tx_guard.c

# make test TESTS="a b" C_ONLY=1: those C tests alone, without the scripts
# (GitHub's runs share the tests out, .github/workflows/ci.yml)
print-tests:
	@echo $(TESTS)

test:
	@mkdir -p $(OUT)/test
	@$(BIG_PEOPLE)
	@# rt NAME COMMAND: run it; ended badly with no failure of its own in its
	@# results (a crash, a Python error) counts as one failure
	@rt() { n=$$1; shift; o=$$("$$@"); s=$$?; printf '%s\n' "$$o"; [ $$s -eq 0 ] \
	    || printf '%s\n' "$$o" | grep -qE ' checks, [1-9][0-9]* failed' \
	    || echo "$$n: stopped (status $$s), 1 checks, 1 failed"; }; \
	in_test() { (cd $(OUT)/test && "$$@"); }; \
	{ for t in $(TESTS); do \
	    eval "src=\$${TEST_SRC_$$t:-}"; \
	    if $(HOSTCC) $(TEST_CFLAGS) tests/test_$$t.c $$src tests/host/host.c lib/lib.c lib/json.c \
	            -lm -o $(OUT)/test/test_$$t; then \
	        rt test_$$t in_test ./test_$$t; \
	    else \
	        echo "test_$$t: did not build, 1 checks, 1 failed"; \
	    fi; \
	done; \
	if [ -z "$(C_ONLY)" ]; then \
	rt test_release python3 ../tools/test_release.py; \
	rt test_fpga_pin python3 ../tools/test_fpga_pin.py; \
	rt test_shackbox_setup python3 ../tools/test_shackbox_setup.py; \
	rt test_build_apps python3 ../tools/test_build_apps.py; \
	rt test_make_release python3 ../tools/test_make_release.py; \
	rt test_eeprom_backup python3 ../tools/test_eeprom_backup.py; \
	rt test_ic705_update python3 ../tools/test_ic705_update.py; \
	rt test_ic705_time python3 ../tools/test_ic705_time.py; \
	rt test_no_pyserial python3 ../tools/test_no_pyserial.py; \
	rt test_ontime_users python3 ../tools/test_ontime_users.py; \
	rt test_update_keys python3 ../tools/test_update_keys.py; \
	rt test_upd_start python3 ../tools/test_upd_start.py; \
	rt test_leave_feeds python3 ../tools/test_leave_feeds.py; \
	rt test_region_code_line python3 ../tools/test_region_code_line.py; \
	rt mktz python3 ../tools/mktz.py --check; \
	rt test_tx_paths python3 ../tools/test_tx_paths.py; \
	rt test_web_names python3 ../tools/test_web_names.py; \
	rt test_c_math python3 ../tools/c_math.py --self-test; \
	rt test_audio_rate python3 ../tools/test_audio_rate.py; \
	rt test_apps_page python3 ../tools/test_apps_page.py; \
	rt test_fake_tq8_guard python3 ../tools/test_fake_tq8_guard.py; \
	rt test_fdv_heap python3 ../tools/test_fdv_heap.py; \
	rt test_fdv_text_readers python3 ../tools/test_fdv_text_readers.py; \
	rt test_wifi_settings_wipe python3 ../tools/test_wifi_settings_wipe.py; \
	rt test_hotspot_open python3 ../tools/test_hotspot_open.py; \
	rt test_txcap python3 ../tools/test_txcap.py; \
	rt test_lo_settled python3 ../tools/test_lo_settled.py; \
	rt test_smeter_gain python3 ../tools/test_smeter_gain.py; \
	rt test_tone_wiring python3 ../tools/test_tone_wiring.py; \
	rt "test_web_ptt_login" node ../tools/test_web_ptt_login.js; \
	rt test_cert_page node ../tools/test_cert_page.js; \
	rt test_web_station node ../tools/test_web_station.js; \
	rt test_remote_page node ../tools/test_remote_page.js; \
	rt test_station_page node ../tools/test_station_page.js; \
	rt test_hotspot_text python3 ../tools/test_hotspot_text.py; \
	rt test_dv_lab_py python3 ../tools/test_dv_lab_py.py; \
	rt test_dv_capture python3 ../../tools/test_dv_capture.py; \
	rt test_fdv_absent python3 ../tools/fdv_absent.py --self-test; \
	rt test_ui_open python3 ../tools/test_ui_open.py; \
	rt test_gui_task python3 ../tools/test_gui_task.py; \
	rt test_menu_tiles python3 ../tools/test_menu_tiles.py; \
	rt test_tx_fp python3 ../tools/test_tx_fp.py; \
	rt test_task_fp python3 ../tools/test_task_fp.py; \
	rt test_dsp_words python3 ../tools/test_dsp_words.py; \
	rt test_start_order python3 ../tools/test_start_order.py; \
	rt test_audio_mono python3 ../tools/test_audio_mono.py; \
	rt test_sd_paths python3 ../tools/test_sd_paths.py; \
	rt test_switch_off python3 ../tools/test_switch_off.py; \
	rt test_settings_bytes python3 ../tools/test_settings_bytes.py; \
	rt test_utc_users python3 ../tools/test_utc_users.py; \
	rt test_secret_kbd_apps python3 ../tools/test_secret_kbd.py; \
	rt test_log_secrets python3 ../tools/test_log_secrets.py; \
	rt test_device_ids python3 ../tools/test_device_ids.py; \
	rt test_fpga_link python3 ../tools/test_fpga_link.py; \
	rt test_call_left python3 ../tools/test_call_left.py; \
	rt test_lmx_start python3 ../tools/test_lmx_start.py; \
	rt check_fpga_pins python3 ../tools/check_fpga_pins.py; \
	rt test_mkboot_app python3 ../tools/test_mkboot_app.py; \
	rt "test_boot_gap.py" python3 ../tools/test_boot_gap.py; \
	rt "test_stage_mem.py" python3 ../tools/test_stage_mem.py; \
	rt "test_web_gz.py" python3 ../tools/test_web_gz.py; \
	rt "test_web_links.py" python3 ../tools/test_web_links.py; \
	rt "test_layout_fonts.py" python3 ../tools/test_layout_fonts.py; \
	rt "test_beacons_fit.py" python3 ../tools/test_beacons_fit.py; \
	rt "test_voice_where.py" python3 ../tools/test_voice_where.py; \
	rt "test_cmd_table.py" python3 ../tools/test_cmd_table.py; \
	rt "test_tx_region_help.py" python3 ../tools/test_tx_region_help.py; \
	rt "test_multi_live.py" python3 ../tools/test_multi_live.py; \
	rt "test_relink.py" python3 ../tools/test_relink.py; \
	rt "test_stack_depth.py" python3 ../tools/test_stack_depth.py; \
	rt "test_lang.py" python3 ../tools/test_lang.py; \
	rt "test_lang_font.py" python3 ../tools/test_lang_font.py; \
	rt test_tr_choice python3 ../tools/test_tr_choice.py; \
	rt test_app_room python3 ../tools/test_app_room.py; \
	rt test_app_port python3 ../tools/test_app_port.py; \
	rt test_app_exit python3 ../tools/test_app_exit.py; \
	rt test_format_subset python3 ../tools/test_format_subset.py; \
	rt "lang gen" python3 ../tools/lang.py gen --check; \
	for f in $(WEB_TESTS); do rt "$$f" node $$f; done; \
	fi; \
	} | awk '{ print } / checks, / { n += $$(NF-3); m += $$(NF-1) } \
	    END { printf "all: %d checks, %d failed\n", n, m; exit m != 0 }'

clean:
	rm -rf $(OUT)

# the browser pages' and the site's tests, by node; not here: mapmake (it
# builds mapbake with cargo) and test_site_real (it needs a release zip)
WEB_TESTS := $(filter-out %/mapmake.test.js %/test_site_real.mjs,\
    $(sort $(wildcard ../../web/test/*.test.js ../../tools/site_test/test_*.mjs)))

# the screen simulator on the PC (docs/SIMULATOR.md): $(OUT)/sim/shackbox-sim
sim:
	$(MAKE) -f sim/sim.mk sim

# the short memory soak over every page and app (docs/cloud/b4-soak.md)
soak:
	$(MAKE) -f sim/sim.mk soak

.PHONY: all boot app apps xara-bench-pc clean test sim soak

# the default layout file goes in by .incbin, which -MMD does not see
$(OUT)/obj/ui/layout_default.o: ui/layout/main.jsonc
# the web pages too, gzip-compressed first (web.c sends them so, with
# "Content-Encoding: gzip"); the link checks that APP.BIN's bytes unpack
# to the pages (tools/web_gz.py check)
GZ := $(OUT)/gz
$(GZ)/%.html.gz: wifi/%.html ../tools/web_gz.py
	@mkdir -p $(dir $@)
	python3 ../tools/web_gz.py pack $< $@
$(GZ)/%.js.gz: wifi/%.js ../tools/web_gz.py
	@mkdir -p $(dir $@)
	python3 ../tools/web_gz.py pack $< $@
$(OUT)/obj/wifi/web_page.o: $(GZ)/web_page.html.gz $(GZ)/hotspot_page.html.gz $(GZ)/kbd_page.html.gz $(GZ)/station_page.html.gz
$(OUT)/obj/wifi/bbs_page.o: $(GZ)/bbs_page.html.gz
$(OUT)/obj/wifi/hamclock_page.o: $(GZ)/hamclock_page.html.gz $(GZ)/hamclock.js.gz
$(OUT)/obj/wifi/cert_page.o: $(GZ)/cert_page.html.gz
$(OUT)/obj/wifi/web_page.o $(OUT)/obj/wifi/bbs_page.o $(OUT)/obj/wifi/hamclock_page.o $(OUT)/obj/wifi/cert_page.o: CFLAGS += -Wa,-I$(GZ)
-include $(shell find $(OUT) -path $(OUT)/sim -prune -o -name '*.d' -print 2>/dev/null)

# test_tx_bands: the transmit band tables from the board (board/ic705/
# board_tx_bands_us.h and _jp.h) equal the ones tx_guard.c held before they moved, entry
# by entry; and with 70 cm from 420 MHz (docs/PORTING.md)
# test_tx_4m: 4 m transmit as after its bench check (drivers/tx_guard.c, #included; the release stays locked)
TESTS += tx_4m
export TEST_SRC_tx_4m := -DTX_GUARD_4M_CHECKED=1
# test_tx_60m: 60 m in Canada's plan (#299) as after its bench check, and test_tx_60m_locked
# as the release has it (drivers/tx_guard.c, #included)
TESTS += tx_60m tx_60m_locked
export TEST_SRC_tx_60m := -DTX_GUARD_60M_CHECKED=1 drivers/txfreq.c
export TEST_SRC_tx_60m_locked := drivers/txfreq.c
# test_tx_630: 630 m transmit, off unless the setting is on (drivers/tx_guard.c, #included)
TESTS += tx_630
# test_tx_seg: the US plan's segments by emission, 47 CFR 97.305(c) (#266; drivers/tx_guard.c,
# #included): with MOD Input (mod_in.c), without it, and with 40 m phone from 7.075 MHz
TESTS += tx_seg tx_seg_nomod tx_seg_7075
export TEST_SRC_tx_seg := drivers/mod_in.c
export TEST_SRC_tx_seg_7075 := -DTX_GUARD_40M_PHONE_7075=1 drivers/mod_in.c
TESTS += tx_bands tx_bands_420
export TEST_SRC_tx_bands := drivers/tx_guard.c
export TEST_SRC_tx_bands_420 := -DTX_GUARD_70CM_FROM_420=1 drivers/tx_guard.c

# transmit phase 3's host tests (docs/TX_STATUS.md), each on the shared
# path with tx_guard's own decisions and, when its PC build is there,
# shackbox-modes' own transmitter (as test_psk_tx), else a stand-in.
# test_feld_tx: Feld Hell on the AUDIO carrier
TESTS += feld_tx
export TEST_SRC_feld_tx := drivers/tx_guard.c \
    $(if $(wildcard $(SBX_MODES_HOST_LIB)),$(SBX_MODES_HOST_LIB) -lpthread -ldl,-DFELD_FAKE_LIB)
# and on its stand-in always, whatever library there is (tests/test_feld_tx_sim.c)
TESTS += feld_tx_sim
export TEST_SRC_feld_tx_sim := drivers/tx_guard.c
# test_scanner_rx: the scanner through every path with tx_guard linked in:
# it never asks to transmit, every tune a receive mode, never cellular
TESTS += scanner_rx
# test_scanner_src: SCANNER's SOURCE (its sets, bands, groups and ADD);
# test_csv_edit: a line of a card's list changed, the power cut at every write
TESTS += scanner_src csv_edit
# test_scanner_lists: several scan lists at once (#293): one pass of them,
# what is on kept, and the lists' files on a card image
TESTS += scanner_lists
# test_ids_make: IDS.BIN made from the operator's list of DMR IDs, by the radio
# and by tools/ids_make.py, read back by the radio's reader and the library's
TESTS += ids_make
export TEST_IDS_TOOL := $(abspath ../tools/ids_make.py)
export TEST_SRC_ids_make := app/ids.c app/ids_csv.c fs/fat.c fs/sd_paths.c \
    $(if $(and $(wildcard $(SBX_MODES_HOST_LIB)),$(wildcard ../../crates/shackbox-ffi/include/shackbox_ids.h)),-DHAVE_SBX \
    -idirafter ../../crates/shackbox-ffi/include $(SBX_MODES_HOST_LIB) -lpthread -ldl)
# test_rptlist: the repeater in use into REPEATER.CSV (MEMORY > SAVE TO REPEATERS)
TESTS += rptlist
export TEST_SRC_rptdir := app/csv_edit.c
export TEST_SRC_rptlist := app/rptdir.c drivers/tone_sql.c
export TEST_SRC_scanner_rx := drivers/tx_guard.c app/scan_look.c drivers/fm_sql.c
export TEST_SRC_scan := app/scan_look.c drivers/fm_sql.c
export TEST_SRC_scanner := app/scan_look.c drivers/fm_sql.c
export TEST_SRC_scanner_src := app/scan_look.c drivers/fm_sql.c
export TEST_SRC_scanner_lists := app/scan_look.c drivers/fm_sql.c
# test_scan_fast: both scans against a simulated radio (the retune, the LO,
# the DSP's averages, late words), by the times alone and by the readings
TESTS += scan_fast
export TEST_SRC_scan_fast := app/scanner.c app/scan.c app/scan_look.c drivers/rx_look.c drivers/fm_sql.c drivers/tone_sql.c \
    dsp/nfm.c dsp/am.c dsp/agc.c dsp/filt.c dsp/fmath.c dsp/tonesq.c
# test_scan_time: the sums of the console's "scan time"
TESTS += scan_time
export TEST_SRC_scan_time := app/scan_time.c
# test_dtmf_tx: DTMF send on the FREQ carrier (FM), the tones made here
TESTS += dtmf_tx
export TEST_SRC_dtmf_tx := drivers/tx_guard.c
# test_vmem_send: voice memory SEND on the AUDIO carrier, vmem.c stood in for
TESTS += vmem_send
export TEST_SRC_vmem_send := drivers/tx_guard.c
# test_dv_send_open: dv_send.c with its switches as they ship, nothing called first
TESTS += dv_send_open
export TEST_SRC_dv_send_open := drivers/chan_listen.c drivers/chan_tone.c app/chan_clear.c drivers/passband.c drivers/fm_sql.c $(addprefix -U,$(TX_SWITCHES)) app/dv_send.c app/picfile.c drivers/tx_guard.c
# test_ardop_tx: ARDOP's frames on the AUDIO carrier, the library's session
# stood in for
TESTS += ardop_tx
export TEST_SRC_ardop_tx := drivers/chan_listen.c drivers/chan_tone.c app/chan_clear.c drivers/passband.c drivers/fm_sql.c drivers/tx_guard.c
# test_ardop_id: ARDOP's CW station ID (97.119) read back from its audio
TESTS += ardop_id
# test_ardop: ARDOP's session task (app/ardop.c), the library stood in for
TESTS += ardop
# test_usb_tx: the PC's sound on the PC carrier, its level watched
TESTS += usb_tx
export TEST_SRC_usb_tx := drivers/tx_guard.c
export TEST_SRC_usb_pass := drivers/usb_desc.c
# MAP.BIN's drawing and text (apps/map/map_draw.c), pure: the test includes it
TESTS += map_draw
# test_map_render: the MAP app reads of a big street map only what it draws
TESTS += map_render
# test_aprs_map: the street map behind the APRS radar (app/aprs_map.c, RC1
# job 11). Over the tiled fixture map through the real reader and geometry
# in the host library: the street map drawn into an RGB565 buffer in the
# radar's window, our place at the centre, the ODbL credit carried, a place
# with no map and a damaged tile handled, work too small reported. Needs
# the host library (sbx_mapfile_*, sbx_map_*).
# test_agc_tx: the receive AGC over a transmission (dsp/agc.c, #250)
TESTS += agc_tx
TESTS += aprs_map
# test_aprs_map_card: its card side (app/aprs_map_card.c) on a slow card: the
# watchdog fed while it reads and draws, no sector read twice in a row
TESTS += aprs_map_card
export TEST_SRC_aprs_map_card := -DAPRS_MAP_FIXTURE="$(abspath ../../tools/mapbake/tests/ocean-tiles.o7m)" $(SBX_MODES_HOST_LIB) -lpthread -ldl
# test_aprs_scr: the full-screen APRS map's view, symbols and labels, touch and
# list order (app/aprs_scr.c), held to the street map reader's projection
TESTS += aprs_scr
export TEST_SRC_aprs_scr := $(SBX_MODES_HOST_LIB) -lpthread -ldl
export TEST_SRC_aprs_map := -DAPRS_MAP_FIXTURE="$(abspath ../../tools/mapbake/tests/ocean-tiles.o7m)" $(SBX_MODES_HOST_LIB) -lpthread -ldl
export TEST_SRC_ardop := drivers/chan_listen.c drivers/chan_tone.c app/chan_clear.c drivers/passband.c drivers/fm_sql.c drivers/tx_guard.c app/sstv_pic.c
# test_xara_tx: XARA's calls wait for a clear frequency (apps/xara, #308), the
# modem stood in for
TESTS += xara_tx
export TEST_SRC_xara_tx := -Iapps/xara -Iapps/kit drivers/chan_listen.c drivers/chan_tone.c app/chan_clear.c drivers/passband.c drivers/fm_sql.c drivers/tx_guard.c app/sstv_pic.c

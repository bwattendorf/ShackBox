# The card apps that were ShackBox pages (docs/APP_PLATFORM.md, "A page as
# an app"): each a line in PAGE_APPS and its own files in NAME_PAGE. The
# firmware (src/Makefile) links them on PAGE_KIT, the simulator
# (sim/sim.mk) on its own parts. NAME_STACK: its decoder's task against the
# deepest it can go (tools/stack_depth.py: TASK HEADER:SIZE SPARE ...).
# NAME_TXLIB, NAME_DISC: what the kit's task calls of it by a pointer (the
# library's sender, the discriminator's listener), for the same check. The
# gui task, page and all, is checked for every one (src/Makefile page_app).
# NAME_AUDIO: an AUDIO mode's start and samples, called by the kit's radio
# task by a pointer (app/gen_tx.h), for that task's.
# the AMBE+2 decoder (apps/kit/kit_voice.c)
KIT_VOICE_SRC := vocoder/ambe_dec.c vocoder/ambe_frame.c vocoder/ambe_parms.c vocoder/ambe_tables.c \
                 vocoder/ambe_dstar_tables.c vocoder/vmath.c vocoder/voc_up6.c
PAGE_APPS := NAVTEX ACARS FOX SAT MORSE POCSAG AIS DPMR WEATHER WLGW PROP ROUTE DXC MESHCORE CUBESAT P25TRUNK PACKET AWARDS LOG MESSAGES NETS WWV BEACONS SELCAL DSC LOGSEND

# MESSAGES.BIN (apps/messages): the ARRL radiogram and ICS-213 forms, built
# and read with the library (shackbox_traffic.h); it writes forms to the
# card and never transmits. No decoder task, so no *_STACK line.
MESSAGES_PAGE := apps/messages/messages_app.c apps/messages/messages_ui.c \
                 apps/messages/msg_store.c apps/messages/msg_form.c
NAVTEX_PAGE := apps/navtex/navtex_app.c apps/navtex/navtex_ui.c apps/navtex/navtex_rx.c \
               apps/navtex/navtex_msg.c apps/navtex/navtex_dec.c apps/rxkit/dig_app.c \
               app/dig_ui.c app/dig_text.c app/dig_half.c app/dig_tune.c app/audio_spec.c \
               app/dig_cfg.c app/pota.c app/dig_cfg2.c app/recfile.c
NAVTEX_STACK := dig_app_task apps/rxkit/dig_app.h:DIG_APP_STACK 2048 --via navtex_tune,navtex_push,navtex_turn

ACARS_PAGE := apps/acars/acars_app.c apps/acars/acars_ui.c apps/acars/acars_rx.c apps/acars/acars_msg.c \
              app/dig_cfg.c app/pota.c app/dig_tune.c app/recfile.c app/sstv_pic.c
ACARS_STACK := acars_task apps/acars/acars_rx.c:STACK 2048

# airband SELCAL alert, receive only (apps/selcal): the kit page and the
# decoder's own task; the alert code is read from the card (SELCAL.TXT)
SELCAL_PAGE := apps/selcal/selcal_app.c apps/selcal/selcal_ui.c apps/selcal/selcal_rx.c
SELCAL_STACK := selcal_task apps/selcal/selcal_rx.c:STACK 2048

DSC_PAGE := apps/dsc/dsc_app.c apps/dsc/dsc_ui.c apps/dsc/dsc_rx.c apps/dsc/dsc_msg.c app/recfile.c
DSC_STACK := dsc_task apps/dsc/dsc_rx.c:STACK 2048

FOX_PAGE := apps/fox/fox_app.c apps/fox/fox_ui.c apps/fox/fox_card.c apps/fox/fox_log.c \
            app/aprs_view.c app/maiden.c app/recfile.c

SAT_PAGE := apps/sat/sat_app.c apps/sat/sat_ui.c apps/sat/sat_trk.c apps/sat/sat_list.c apps/sat/sat_look.c \
            apps/sat/sat_math.c apps/sat/sat_sgp4.c apps/sat/sat_sky.c apps/sat/sat_tune.c apps/sat/sat_up.c apps/kit/kit_uplink.c app/maiden.c app/civil.c
SAT_STACK := sat_task apps/sat/sat_trk.c:STACK 2048

# the side tone and the paddle (app/morse_play.c) are ShackBox's too: the start-up greeting
MORSE_PAGE := apps/morse/morse_app.c apps/kit/kit_paddle.c apps/morse/morse_ui.c apps/morse/morse_run.c apps/morse/morse_card.c \
              app/morse_play.c

# on the FM discriminator (apps/kit/kit_disc.c: every keying refused meanwhile)
POCSAG_PAGE := apps/pocsag/pocsag_app.c apps/pocsag/pocsag_ui.c apps/pocsag/pocsag_rx.c apps/pocsag/pocsag_msg.c \
               apps/kit/kit_disc.c app/dig_cfg.c app/pota.c app/dig_cfg2.c app/recfile.c
POCSAG_DISC := lis_start,pocsag_rx_samples
POCSAG_STACK := pocsag_task apps/pocsag/pocsag_rx.c:STACK 2048
AIS_PAGE := apps/ais/ais_app.c apps/ais/ais_ui.c apps/ais/ais_rx.c apps/ais/ais_msg.c apps/kit/kit_disc.c \
            app/aprs_view.c app/maiden.c app/dig_cfg.c app/pota.c app/dig_cfg2.c app/recfile.c
AIS_DISC := lis_start,ais_rx_samples
AIS_STACK := ais_task apps/ais/ais_rx.c:STACK 2048

# its decoder and the voice's run in the kit's task (kit_disc.h)
DPMR_PAGE := apps/dpmr/dpmr_app.c apps/dpmr/dpmr_ui.c apps/dpmr/dpmr_rx.c apps/dpmr/dpmr_cfg.c apps/kit/kit_disc.c apps/kit/kit_voice.c \
             app/recfile.c $(KIT_VOICE_SRC)
DPMR_DISC := lis_start,dpmr_rx_samples,voice_in

# 1200 bit/s BPSK satellite telemetry (crates/bpsk1200, receive only); its
# own decode task takes the kit's 16 kHz feed, no discriminator, no library
# resample. recfile.c: the card record's date.
CUBESAT_PAGE := apps/cubesat/cubesat_app.c apps/cubesat/cubesat_ui.c apps/cubesat/cubesat_rx.c \
                apps/cubesat/cubesat_data.c app/recfile.c
CUBESAT_STACK := cubesat_task apps/cubesat/cubesat_rx.c:STACK 2048
# P25 TRUNK (apps/p25trunk): the follower engine (app/p25_trunk.c, which
# names no radio and ports with the app) runs in the kit's discriminator
# task (apps/kit/kit_disc.c); receive only, nothing keys. Its own screen
# functions are p25t_ui_*; TRUNK.CSV is read by the remote task.
P25TRUNK_PAGE := apps/p25trunk/p25t_app.c apps/p25trunk/p25t_ui.c apps/p25trunk/p25t_run.c \
                 app/p25_trunk.c apps/kit/kit_disc.c
P25TRUNK_CALLS := p25t_ui_build,p25t_ui_update,p25t_ui_closed
P25TRUNK_DISC := lis_start,p25t_rx_samples
# a 1200 AX.25/FX.25/IL2P and 9600 G3RUH monitor on the discriminator
# (shackbox_pktmon.h, shackbox_g3ruh.h); receive only, nothing keys
PACKET_PAGE := apps/packet/packet_app.c apps/packet/packet_ui.c apps/packet/packet_rx.c \
               apps/packet/packet_mon.c apps/kit/kit_disc.c
PACKET_DISC := pkt_rx_start,pkt_rx_samples

# Wi-Fi in an app (apps/kit/kit_wifi.h): the module's driver and task, and
# TI's host driver; an app adds the connections it makes
# (dns_msg.c: for wifi/tcp_stream.c; wifi_roots.c: the root certificates a checked link names, SET > WLAN Set)
KIT_WIFI_SRC := apps/kit/kit_wifi.c lib/dns_msg.c wifi/nwp.c wifi/nwp_pass.c wifi/wifi.c wifi/wifi_nets.c wifi/wifi_roots.c $(SL_FILES)
WEATHER_PAGE := apps/weather/weather_app.c apps/weather/wx.c apps/weather/wx_fetch.c apps/weather/wx_ui.c app/cfg_file.c \
                apps/weather/wx_radar.c apps/weather/wx_radar_ui.c app/https_get.c app/http_req.c app/inflate.c app/maiden.c \
                app/track_log.c app/dig_ui.c wifi/tcp_stream.c $(KIT_WIFI_SRC)
WEATHER_CALLS := wx_ui_build,wx_ui_update,wx_ui_closed

# PROP (PROP.BIN): the HF propagation estimate (crates/propagation, sbx_prop_*).
# Receive and display only: no decoder task, no transmit, no Wi-Fi; the gui
# task (prop_ui_*) is the default page_calls, checked for stack like the rest.
PROP_PAGE := apps/prop/prop_app.c apps/prop/prop_ui.c
# DX CLUSTER: DX spots from a telnet cluster over Wi-Fi, nothing on the air
# (apps/dxc, crates/dxcluster). The library parses; this app owns the one
# TCP stream (wifi/tcp_stream.c); it sends the login, and SPOT ME when asked.
DXC_PAGE := apps/dxc/dxc_app.c apps/dxc/dxc_ui.c apps/dxc/dxc_net.c apps/dxc/dxc_cfg.c apps/dxc/dxc_act.c app/pota.c \
            app/cfg_file.c wifi/tcp_stream.c $(KIT_WIFI_SRC)
# MESHCORE: a MeshCore mesh through the operator's own LoRa board on their
# network (apps/meshcore, crates/meshcore, docs/MESHCORE.md); nothing on the air
# from this radio. dxc_cfg.c: a host name's check.
MESHCORE_PAGE := apps/meshcore/mesh_app.c apps/meshcore/mesh_ui.c apps/meshcore/mesh_net.c apps/meshcore/mesh_card.c apps/dxc/dxc_cfg.c \
                 app/maiden.c app/cfg_file.c wifi/tcp_stream.c $(KIT_WIFI_SRC)

# Winlink's files (WINLINK.BIN's and WLGW.BIN's): the mail on the card, a
# session, the gateway list
WL_SRC := apps/winlink/wl_msg.c apps/winlink/wl_cfg.c apps/winlink/wl_http.c apps/winlink/wl_cat.c \
          apps/winlink/wlgw_run.c wifi/tcp_stream.c app/dig_cfg2.c app/dig_ui.c $(KIT_WIFI_SRC)
# the list only: no mail, no session, nothing on the air
WLGW_PAGE := $(KIT_STATION_SRC) apps/wlgw/wlgw_app.c apps/wlgw/wlgw_ui.c app/maiden.c $(WL_SRC)

# repeaters along a GPX track or waypoint list, in travel order; a row
# tunes with the repeater directory's own tuning (app/rptdir.c), so there
# is one copy of it. No decoder task, no Wi-Fi; nothing transmits.
ROUTE_PAGE := apps/route/route_app.c apps/route/route_ui.c apps/route/route_file.c app/rptdir.c
# WWV/WWVH time signals (apps/wwv/wwv_rx.h): the kit's 16 kHz AM audio to
# shackbox-modes' 100 Hz time-code decoder, the UTC date and time shown so
# the clock can be checked with no GPS; receive only, no task of its own
# (the decode runs in the gui pump), so no NAME_STACK or NAME_DISC
WWV_PAGE := apps/wwv/wwv_app.c apps/wwv/wwv_ui.c apps/wwv/wwv_rx.c
# the NCDXF/IARU HF beacon monitor (apps/beacons): no audio, no own task;
# the clock (app/timeset.c, in PAGE_KIT) and the schedule/geometry library
BEACONS_PAGE := apps/beacons/beacons_app.c apps/beacons/beacons_ui.c

# The pages that also transmit: only on the shared path (app/gen_tx.h), each
# mode locked until its bench check. Their files are app/'s, where the
# transmit tests hold them; kit_tx.c sends their FREQ carrier. Built as the
# others, with the header's transmit flag (--app-tx).
TX_PAGE_APPS := HELL SSTV RTTY PSK OLIVIA ARDOP WINLINK
HELL_PAGE := apps/hell/hell_app.c apps/kit/kit_tx.c app/hell_ui.c app/hell_rx.c app/hell_strip.c app/hell_tx.c \
             app/feld_tx.c app/dig_ui.c app/dig_text.c app/dig_half.c app/dig_tune.c app/audio_spec.c \
             app/dig_cfg.c app/pota.c app/dig_cfg2.c app/recfile.c
HELL_AUDIO := sbx_hell_tx_start,sbx_hell_tx_audio
HELL_TXLIB := sbx_fmhell_tx_config,sbx_fmhell_tx_send,sbx_fmhell_tx_start,sbx_fmhell_tx_sample
HELL_STACK := hell_task app/hell_rx.c:STACK 2048

SSTV_PAGE := apps/sstv/sstv_app.c apps/kit/kit_tx.c app/sstv_ui.c app/sstv_rx.c app/sstv_pd.c app/sstv_pic.c \
             app/sstv_tx.c app/dig_cfg.c app/pota.c app/dig_cfg2.c app/recfile.c
SSTV_TXLIB := sbx_sstv_tx_start,sbx_sstv_tx_read_freq
SSTV_STACK := sstv_task app/sstv_rx.c:STACK 2048

RTTY_PAGE := $(KIT_STATION_SRC) apps/rtty/rtty_app.c apps/rtty/rtty_dec.c apps/rxkit/dig_app.c apps/kit/kit_tx.c app/rtty_ui.c app/rtty_tx.c \
             app/macro_ui.c app/macro_set.c apps/rxkit/text_note.c app/dig_ui.c app/dig_text.c app/dig_half.c app/dig_tune.c app/audio_spec.c \
             app/dig_cfg.c app/pota.c app/dig_cfg2.c
RTTY_TXLIB := sbx_rtty_tx_config,sbx_rtty_tx_send,sbx_rtty_tx_start,sbx_rtty_tx_sample
RTTY_STACK := dig_app_task apps/rxkit/dig_app.h:DIG_APP_STACK 2048 --via rtty_tune,rtty_push,rtty_turn

PSK_PAGE := $(KIT_STATION_SRC) apps/psk/psk_app.c apps/psk/psk_run.c apps/rxkit/dig_app.c app/psk_ui.c app/psk_tx.c app/psk_dec.c vocoder/vmath.c \
            app/macro_ui.c app/macro_set.c apps/rxkit/text_note.c app/dig_ui.c app/dig_text.c app/dig_half.c app/dig_tune.c app/audio_spec.c \
             app/dig_cfg.c app/pota.c app/dig_cfg2.c
PSK_AUDIO := sbx_psk_tx_start,sbx_psk_tx_audio
PSK_STACK := dig_app_task apps/rxkit/dig_app.h:DIG_APP_STACK 2048 --via psk_tune,psk_push,psk_turn,psk_text

OLIVIA_PAGE := $(KIT_STATION_SRC) apps/olivia/olivia_app.c apps/olivia/olivia_run.c apps/kit/kit_tx.c app/olivia_ui.c app/olivia_rx.c app/olivia_tx.c \
               app/dig_ui.c app/dig_text.c app/dig_half.c app/dig_tune.c app/audio_spec.c \
             app/dig_cfg.c app/pota.c app/dig_cfg2.c
OLIVIA_TXLIB := sbx_olivia_tx_config,sbx_olivia_tx_send,sbx_olivia_tx_start,sbx_olivia_tx_freq
OLIVIA_STACK := olivia_task apps/olivia/olivia_run.c:STACK 2048 --via olivia_rx_push

ARDOP_SRC := app/ardop.c app/ardop_tx.c app/ardop_id.c app/sstv_pic.c
ARDOP_PAGE := apps/ardop/ardop_app.c app/ardop_ui.c $(ARDOP_SRC) app/dig_cfg2.c app/dig_ui.c
ARDOP_AUDIO := ardop_tx_audio
ARDOP_STACK := ardop_task app/ardop.c:STACK 2048
# mail over Wi-Fi or this app's own modem: ARDOP (apps/winlink/wl_link.h)
WINLINK_PAGE := $(KIT_STATION_SRC) apps/winlink/wl_app.c apps/winlink/wl_ui.c apps/winlink/wl_run.c apps/winlink/wl_link_ardop.c $(ARDOP_SRC) $(WL_SRC)
WINLINK_CALLS := wl_ui_build,wl_ui_update,wl_ui_closed
WINLINK_AUDIO := ardop_tx_audio
WINLINK_STACK := ardop_task app/ardop.c:STACK 2048

# LOG SEND (apps/logsend): the LoTW certificate manager. Lists the certs
# sealed on the card (app/cert_store.c over the fat.h driver app/cert_store_card.c),
# loads a new .p12 from the card and seals
# the key under the radio-typed passphrase (crates/tq8). The decisions are the
# pure, host-tested app/cert_logic.c and app/cert_flow.c. It signs the log's
# contacts and sends them to LoTW (logsend_run.c, wifi/tcp_stream.c), and to
# QRZ, eQSL, Club Log, HamQTH and Wavelog (logsend_rec.c). Club Log needs a key
# that it gives ShackBox: a build that has it adds -DLS_CLUBLOG_KEY to its
# CFLAGS; it is never in a file here. No
# decoder task, no transmit. The gui task (logsend_ui_*) is the default page_calls.
# FROM THE WEB PAGE is not in it: nothing serves in an app (docs/APP_PLATFORM.md,
# tools/test_app_port.py). With that rule's exception this is cert_web.c,
# cert_page.S, web_guard.c, web_sess.c and web_enc.c, all of the Wi-Fi folder.
LOGSEND_WEB  := apps/logsend/logsend_noweb.c
LOGSEND_PAGE := apps/logsend/logsend_app.c apps/logsend/logsend_ui.c \
                apps/logsend/logsend_load.c apps/logsend/logsend_tq8.c \
                apps/logsend/logsend_job.c apps/logsend/logsend_loc.c apps/logsend/logsend_web.c \
                apps/logsend/logsend_queue.c apps/logsend/logsend_send.c apps/logsend/logsend_rows.c \
                apps/logsend/logsend_run.c apps/logsend/logsend_net.c apps/logsend/logsend_sendui.c \
                apps/logsend/logsend_login.c apps/logsend/logsend_rec.c apps/logsend/logsend_svcui.c \
                app/cert_store.c app/cert_store_card.c app/cert_logic.c app/cert_flow.c \
                app/cert_recv.c app/log_locs.c app/log_locs_card.c app/dxcc.c app/dxcc_tab.c fs/fat_wipe.c \
                ui/secret_kbd.c $(LOGSEND_WEB) \
                app/qso_resolve.c wifi/tcp_stream.c \
                apps/kit/kit_random.c $(KIT_WIFI_SRC)
# its own task: the .p12's reader, the sealing and the signing (crates/tq8),
# seconds of sums and 12 kB of buffers on the stack
# Its jobs are called through a pointer (ls_job_start), and so are the two
# the sending's sums and link call back: each named, or the check passes a
# job deeper than the stack. (A name that is static in two files is not found.)
LOGSEND_JOBS  := job_look,job_fields,job_seal,ls_run_look,ls_run_sign,ls_run_send,ls_run_again,ls_run_one,ls_run_mark,ls_run_anew,ls_run_link,go_on,opening,wanted,begin,on_record,on_sta,on_member,ls_rec_run_look,ls_rec_run_send,ls_rec_run_again,ls_rec_run_save,ls_rec_run_forget,rec_go,rec_begin,rec_record,rec_sta,rec_read,random_in,body_qrz,body_eqsl,body_clublog,body_hamqth,body_wavelog
LOGSEND_STACK := ls_task apps/logsend/logsend_job.h:LS_JOB_STACK 2048 --call $(LOGSEND_JOBS)

# the net finder and calendar (apps/nets): the net list on the card, what is
# on now and next, a touch tunes. No decoder task, no transmit, receive only.
NETS_PAGE := apps/nets/nets_app.c apps/nets/nets_ui.c apps/nets/nets_card.c \
             apps/nets/nets_view.c apps/nets/nets_band.c apps/nets/nets_clock.c

# The app to copy (docs/MAKE_AN_APP.md): built and tested as the pages are
# (firmware/build.py --test, tools/test_sim_apps.py), not put on the card.
TEMPLATE_APPS := TEMPLATE
TEMPLATE_CALLS := build,update,closed
TEMPLATE_PAGE := apps/template/template_app.c apps/template/level.c

# AWARDS: award progress from the radio's own ADIF logs, read-only; its ADIF
# export for upload on a PC. No radio, no transmit, no Wi-Fi.
AWARDS_PAGE := apps/awards/awards_app.c apps/awards/awards_work.c apps/awards/awards_card.c \
               apps/awards/awards_ui.c app/qso_resolve.c

# LOG: the one whole-radio logbook (BOOK\LOG.ADI), newest first, a screen at
# a time; browse now, search/edit/export/import to come. Read-only, no TX.
LOG_PAGE := apps/log/log_app.c apps/log/log_card.c apps/log/log_ui.c apps/log/log_browse.c \
            apps/log/log_search.c apps/log/log_edit.c apps/log/log_import.c apps/log/log_tidy.c \
            app/qso_resolve.c
AWARDS_CALLS := awards_ui_build,awards_ui_update,awards_ui_closed
MESSAGES_CALLS := msg_ui_build,msg_ui_update,msg_ui_closed

# where the moved pages' headers are, for them, dig_cfg.c (the settings all
# of them share), the tests and the simulator
PAGE_INC := -Iapps/kit -Iapps/meshcore -Iapps/rxkit -Iapps/navtex -Iapps/acars -Iapps/fox -Iapps/sat -Iapps/morse -Iapps/pocsag -Iapps/ais -Iapps/dpmr -Iapps/olivia -Iapps/weather -Iapps/winlink -Iapps/wlgw -Iapps/prop -Iwifi -Iapps/route -Iapps/dxc -Iapps/cubesat -Iapps/p25trunk -Iapps/packet -Iapps/awards -Iapps/log -Iapps/nets -Iapps/wwv -Iapps/selcal -Iapps/dsc -Iapps/logsend

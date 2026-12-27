# Host test of the C interface. OPEN705 points at a clone of Open705.
OPEN705 ?= ../../../../Open705
ROOT    := ../../..
LIB     := $(ROOT)/target/release/libshackbox_modes.a

test: test_host test_wspr test_ft8 test_rtty test_hell test_fmhell test_vara_rx test_ardop test_psk test_acars test_sat test_satup test_sstv test_contest test_emergency test_traffic test_fx25 test_il2p test_olivia test_skim test_wefax test_jt65 test_jt9 test_js8 test_js8_inbox test_sideband test_dstar test_voicemem test_g3ruh test_bpsk1200 test_aprsfreq test_aprsmsg test_ft8pick test_rptdir test_presets test_chirp test_eq test_p25t test_p25p2 test_track test_rotator test_fdnet test_fdfeed test_kmem test_macro test_pocsag test_tonesq test_tz test_webptt test_webmic test_update test_pskreport test_civ test_dpmr test_ais test_cw_sidetone test_awards test_pota test_winlink test_wlbox test_ft4tx test_hamclock test_weather test_wlcms test_wlgw test_xara test_morse test_lookup test_mapfile test_ids test_prop test_mod_tx test_netfinder test_sota test_msk144 test_fst4w test_dxc test_crossmode test_skimalert test_route test_battery test_beacon test_heard test_rxgrp test_sntp test_tx_only_size test_dvdir test_iax2 test_cardcheck test_bugreport test_codeplug test_wwv test_ncdxf test_selcal test_nwrsame test_ale test_dsc test_mqtt test_logj test_tq8
	./test_host
	./test_sntp
	./test_rxgrp
	./test_heard
	./test_mqtt
	./test_wspr
	./test_ft8
	./test_rtty
	./test_hell
	./test_fmhell
	./test_vara_rx
	./test_ardop
	./test_psk
	./test_acars
	./test_selcal
	./test_nwrsame
	./test_sat
	./test_satup
	./test_sstv
	./test_contest
	./test_emergency
	./test_traffic
	./test_fx25
	./test_il2p
	./test_olivia
	./test_skim
	./test_skimalert
	./test_wefax
	./test_dstar
	./test_voicemem
	./test_jt65
	./test_jt9
	./test_js8
	./test_js8_inbox
	./test_sideband
	./test_g3ruh
	./test_mod_tx
	./test_bpsk1200
	./test_aprsfreq
	./test_beacon
	./test_ncdxf
	./test_aprsmsg
	./test_ft8pick
	./test_rptdir
	./test_route
	./test_dvdir
	./test_iax2
	./test_presets
	./test_chirp
	./test_codeplug
	./test_wwv
	./test_dsc
	./test_tq8
	./test_eq
	./test_battery
	./test_track
	./test_rotator
	./test_fdnet
	./test_fdfeed
	./test_kmem
	./test_macro
	./test_cw_sidetone
	./test_pocsag
	./test_tonesq
	./test_tz
	./test_webptt
	./test_pskreport
	./test_update
	./test_webmic
	./test_civ
	./test_dpmr
	./test_crossmode
	./test_ais
	./test_awards
	./test_pota
	./test_winlink
	./test_wlbox
	./test_ft4tx
	./test_hamclock
	./test_weather
	./test_mapfile
	./test_ids
	./test_wlcms
	./test_wlgw
	./test_xara
	./test_morse
	./test_p25t
	./test_p25p2
	./test_lookup
	./test_netfinder
	./test_sota
	./test_prop
	./test_dxc
	./test_fst4w
	./test_msk144
	./test_cardcheck
	./test_bugreport
	./test_ale
	./test_logj

$(LIB):
	cd $(ROOT) && cargo build --release -p shackbox-ffi

test_bugreport: test_bugreport.c ../include/shackbox_bugreport.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_bugreport.c $(LIB) -lm -lpthread -ldl -o $@

test_logj: test_logj.c ../include/shackbox_logj.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_logj.c $(LIB) -lm -lpthread -ldl -o $@

test_host: test_host.c aprs_mode.c ../include/shackbox_aprs.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include -I$(OPEN705)/src/modes \
		test_host.c aprs_mode.c $(LIB) -lm -lpthread -ldl -o $@

test_wspr: test_wspr.c wspr_mode.c ../include/shackbox_wspr.h ../include/shackbox_marschat.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include -I$(OPEN705)/src/modes \
		test_wspr.c wspr_mode.c $(LIB) -lm -lpthread -ldl -o $@

test_ft8: test_ft8.c ft8_mode.c ../include/shackbox_ft8.h ../include/shackbox_ft8q.h ../include/shackbox_log.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include -I$(OPEN705)/src/modes \
		test_ft8.c ft8_mode.c $(LIB) -lm -lpthread -ldl -o $@

test_rtty: test_rtty.c rtty_mode.c ../include/shackbox_rtty.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include -I$(OPEN705)/src/modes \
		test_rtty.c rtty_mode.c $(LIB) -lm -lpthread -ldl -o $@

test_hell: test_hell.c ../include/shackbox_hell.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include -I$(OPEN705)/src/modes \
		test_hell.c $(LIB) -lm -lpthread -ldl -o $@

test_fmhell: test_fmhell.c fmhell_mode.c ../include/shackbox_fmhell.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include -I$(OPEN705)/src/modes \
		test_fmhell.c fmhell_mode.c $(LIB) -lm -lpthread -ldl -o $@

test_vara_rx: test_vara_rx.c ../include/shackbox_vara_rx.h ../include/shackbox_rxmode.h $(LIB)
	$(CC) -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -O2 -I../include \
		test_vara_rx.c $(LIB) -lm -lpthread -ldl -o $@

test_ardop: test_ardop.c ../include/shackbox_ardop.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include -I$(OPEN705)/src/modes \
		test_ardop.c $(LIB) -lm -lpthread -ldl -o $@

test_acars: test_acars.c ../include/shackbox_acars.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_acars.c $(LIB) -lm -lpthread -ldl -o $@

test_selcal: test_selcal.c ../include/shackbox_selcal.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_selcal.c $(LIB) -lm -lpthread -ldl -o $@

test_nwrsame: test_nwrsame.c ../include/shackbox_nwrsame.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_nwrsame.c $(LIB) -lm -lpthread -ldl -o $@

test_jt65: test_jt65.c ../include/shackbox_jt65.h ../include/shackbox_rxmode.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_jt65.c $(LIB) -lm -lpthread -ldl -o $@

test_jt9: test_jt9.c ../include/shackbox_jt9.h ../include/shackbox_rxmode.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_jt9.c $(LIB) -lm -lpthread -ldl -o $@

test_fst4w: test_fst4w.c ../include/shackbox_fst4w.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_fst4w.c $(LIB) -lm -lpthread -ldl -o $@

test_msk144: test_msk144.c msk_ping.h ../include/shackbox_msk144.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_msk144.c $(LIB) -lm -lpthread -ldl -o $@

test_psk: test_psk.c ../include/shackbox_psk.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_psk.c $(LIB) -lm -lpthread -ldl -o $@

test_sat: test_sat.c ../include/shackbox_sat.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_sat.c $(LIB) -lm -lpthread -ldl -o $@

test_satup: test_satup.c ../include/shackbox_sat.h ../include/shackbox_satup.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_satup.c $(LIB) -lm -lpthread -ldl -o $@

test_ft4tx: test_ft4tx.c ../include/shackbox_ft4.h ../include/shackbox_ft8.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include -I$(OPEN705)/src/modes \
		test_ft4tx.c $(LIB) -lm -lpthread -ldl -o $@

test_sstv: test_sstv.c ../include/shackbox_sstv.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_sstv.c $(LIB) -lm -lpthread -ldl -o $@

test_awards: test_awards.c ../include/shackbox_awards.h ../include/shackbox_logsync.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_awards.c $(LIB) -lm -lpthread -ldl -o $@

test_pota: test_pota.c ../include/shackbox_pota.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_pota.c $(LIB) -lm -lpthread -ldl -o $@

test_contest: test_contest.c ../include/shackbox_contest.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_contest.c $(LIB) -lm -lpthread -ldl -o $@

test_emergency: test_emergency.c ../include/shackbox_emergency.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_emergency.c $(LIB) -lm -lpthread -ldl -o $@

test_traffic: test_traffic.c ../include/shackbox_traffic.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_traffic.c $(LIB) -lm -lpthread -ldl -o $@

test_fx25: test_fx25.c ../include/shackbox_fx25.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_fx25.c $(LIB) -lm -lpthread -ldl -o $@

test_mod_tx: test_mod_tx.c ../include/shackbox_g3ruh.h ../include/shackbox_fx25.h ../include/shackbox_il2p.h ../include/shackbox_aprs.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_mod_tx.c $(LIB) -lm -lpthread -ldl -o $@

test_il2p: test_il2p.c ../include/shackbox_il2p.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_il2p.c $(LIB) -lm -lpthread -ldl -o $@

test_olivia: test_olivia.c ../include/shackbox_olivia.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_olivia.c $(LIB) -lm -lpthread -ldl -o $@

test_skim: test_skim.c ../include/shackbox_skim.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_skim.c $(LIB) -lm -lpthread -ldl -o $@

test_skimalert: test_skimalert.c ../include/shackbox_skimalert.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_skimalert.c $(LIB) -lm -lpthread -ldl -o $@

test_wefax: test_wefax.c ../include/shackbox_wefax.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_wefax.c $(LIB) -lm -lpthread -ldl -o $@

test_sideband: test_sideband.c ../include/shackbox_sideband.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_sideband.c $(LIB) -lm -lpthread -ldl -o $@

test_dstar: test_dstar.c ../include/shackbox_dstar.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_dstar.c $(LIB) -lm -lpthread -ldl -o $@

test_voicemem: test_voicemem.c ../include/shackbox_voicemem.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_voicemem.c $(LIB) -lm -lpthread -ldl -o $@

test_g3ruh: test_g3ruh.c ../include/shackbox_g3ruh.h $(LIB)
	$(CC) -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -O2 -I../include \
		test_g3ruh.c $(LIB) -lm -lpthread -ldl -o $@

test_bpsk1200: test_bpsk1200.c ../include/shackbox_bpsk1200.h $(LIB)
	$(CC) -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -O2 -I../include \
		test_bpsk1200.c $(LIB) -lm -lpthread -ldl -o $@

test_aprsfreq: test_aprsfreq.c ../include/shackbox_aprsfreq.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_aprsfreq.c $(LIB) -lm -lpthread -ldl -o $@

test_ft8pick: test_ft8pick.c ../include/shackbox_ft8pick.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_ft8pick.c $(LIB) -lm -lpthread -ldl -o $@

test_eq: test_eq.c ../include/shackbox_eq.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_eq.c $(LIB) -lm -lpthread -ldl -o $@

test_battery: test_battery.c ../include/shackbox_battery.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_battery.c $(LIB) -lm -lpthread -ldl -o $@

test_presets: test_presets.c ../include/shackbox_presets.h ../include/shackbox_rptdir.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_presets.c $(LIB) -lm -lpthread -ldl -o $@

test_rptdir: test_rptdir.c ../include/shackbox_rptdir.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_rptdir.c $(LIB) -lm -lpthread -ldl -o $@

test_route: test_route.c ../include/shackbox_route.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_route.c $(LIB) -lm -lpthread -ldl -o $@

test_dvdir: test_dvdir.c ../include/shackbox_dvdir.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_dvdir.c $(LIB) -lm -lpthread -ldl -o $@

test_weather: test_weather.c ../include/shackbox_weather.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_weather.c $(LIB) -lm -lpthread -ldl -o $@

test_hamclock: test_hamclock.c ../include/shackbox_hamclock.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_hamclock.c $(LIB) -lm -lpthread -ldl -o $@

test_track: test_track.c ../include/shackbox_track.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_track.c $(LIB) -lm -lpthread -ldl -o $@

test_rotator: test_rotator.c ../include/shackbox_rotator.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_rotator.c $(LIB) -lm -lpthread -ldl -o $@

test_fdnet: test_fdnet.c ../include/shackbox_fdnet.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_fdnet.c $(LIB) -lm -lpthread -ldl -o $@

test_fdfeed: test_fdfeed.c ../include/shackbox_fdnet.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_fdfeed.c $(LIB) -lm -lpthread -ldl -o $@

test_winlink: test_winlink.c ../include/shackbox_winlink.h $(LIB)
	$(CC) -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -O2 -I../include \
		test_winlink.c $(LIB) -lm -lpthread -ldl -o $@

test_wlbox: test_wlbox.c ../include/shackbox_winlink.h $(LIB)
	$(CC) -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -O2 -I../include \
		test_wlbox.c $(LIB) -lm -lpthread -ldl -o $@

test_kmem: test_kmem.c ../include/shackbox_kmem.h ../include/shackbox_cw.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_kmem.c $(LIB) -lm -lpthread -ldl -o $@

test_macro: test_macro.c ../include/shackbox_macro.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_macro.c $(LIB) -lm -lpthread -ldl -o $@

test_pocsag: test_pocsag.c ../include/shackbox_pocsag.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_pocsag.c $(LIB) -lm -lpthread -ldl -o $@

test_aprsmsg: test_aprsmsg.c ../include/shackbox_aprsmsg.h ../include/shackbox_aprs.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_aprsmsg.c $(LIB) -lm -lpthread -ldl -o $@

test_tonesq: test_tonesq.c ../include/shackbox_tonesq.h $(LIB)
	$(CC) -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -O2 -I../include \
		test_tonesq.c $(LIB) -lm -lpthread -ldl -o $@

test_prop: test_prop.c ../include/shackbox_prop.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_prop.c $(LIB) -lm -lpthread -ldl -o $@

test_mapfile: test_mapfile.c ../include/shackbox_mapfile.h ../include/shackbox_map.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_mapfile.c $(LIB) -lm -lpthread -ldl -o $@

test_ids: test_ids.c ../include/shackbox_ids.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_ids.c $(LIB) -lm -lpthread -ldl -o $@

test_netfinder: test_netfinder.c ../include/shackbox_netfinder.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_netfinder.c $(LIB) -lm -lpthread -ldl -o $@

test_tz: test_tz.c ../include/shackbox_tz.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_tz.c $(LIB) -lm -lpthread -ldl -o $@

test_sota: test_sota.c ../include/shackbox_sota.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_sota.c $(LIB) -lm -lpthread -ldl -o $@

test_dxc: test_dxc.c ../include/shackbox_dxc.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_dxc.c $(LIB) -lm -lpthread -ldl -o $@

test_pskreport: test_pskreport.c ../include/shackbox_pskreport.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_pskreport.c $(LIB) -lm -lpthread -ldl -o $@

test_webptt: test_webptt.c ../include/shackbox_webptt.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_webptt.c $(LIB) -lm -lpthread -ldl -o $@

test_update: test_update.c test_update_fixture.h ../include/shackbox_update.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_update.c $(LIB) -lm -lpthread -ldl -o $@

test_webmic: test_webmic.c ../include/shackbox_webmic.h ../include/shackbox_webptt.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_webmic.c $(LIB) -lm -lpthread -ldl -o $@

test_codeplug: test_codeplug.c ../include/shackbox_codeplug.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_codeplug.c $(LIB) -lm -lpthread -ldl -o $@

test_wwv: test_wwv.c ../include/shackbox_wwv.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_wwv.c $(LIB) -lm -lpthread -ldl -o $@

test_tq8: test_tq8.c ../include/shackbox_tq8.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_tq8.c $(LIB) -lm -lpthread -ldl -o $@

test_chirp: test_chirp.c ../include/shackbox_chirp.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_chirp.c $(LIB) -lm -lpthread -ldl -o $@

test_civ: test_civ.c ../include/shackbox_civ.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_civ.c $(LIB) -lm -lpthread -ldl -o $@

test_dpmr: test_dpmr.c ../include/shackbox_dpmr.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_dpmr.c $(LIB) -lm -lpthread -ldl -o $@

test_crossmode: test_crossmode.c ../include/shackbox_crossmode.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_crossmode.c $(LIB) -lm -lpthread -ldl -o $@

test_ais: test_ais.c ../include/shackbox_ais.h $(LIB)
	$(CC) -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -O2 -I../include \
		test_ais.c $(LIB) -lm -lpthread -ldl -o $@

test_heard: test_heard.c ../include/shackbox_heard.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_heard.c $(LIB) -lm -lpthread -ldl -o $@

test_mqtt: test_mqtt.c ../include/shackbox_mqtt.h ../include/shackbox_heard.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_mqtt.c $(LIB) -lm -lpthread -ldl -o $@

test_rxgrp: test_rxgrp.c ../include/shackbox_rxgrp.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_rxgrp.c $(LIB) -lm -lpthread -ldl -o $@

test_sntp: test_sntp.c ../include/shackbox_sntp.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_sntp.c $(LIB) -lm -lpthread -ldl -o $@

test_cardcheck: test_cardcheck.c ../include/shackbox_cardcheck.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_cardcheck.c $(LIB) -lm -lpthread -ldl -o $@

clean:
	rm -f test_js8 test_js8_inbox test_aprsmsg test_satup test_host test_wspr test_ft8 test_rtty test_hell test_fmhell test_vara_rx test_ardop test_psk test_acars test_sat test_sstv test_contest test_emergency test_traffic test_fx25 test_il2p test_olivia test_skim test_wefax test_jt65 test_jt9 test_sideband test_dstar test_voicemem test_g3ruh test_bpsk1200 test_aprsfreq test_ft8pick test_rptdir test_presets test_chirp test_eq test_track test_rotator test_fdnet test_fdfeed test_kmem test_macro test_pocsag test_tonesq test_tz test_webptt test_webmic test_update test_pskreport test_civ test_dpmr test_ais test_awards test_winlink test_wlbox test_hamclock test_weather test_wlcms test_wlgw test_xara test_morse test_lookup test_mapfile test_ids test_prop test_tx_only test_p25t test_mod_tx test_netfinder test_sota test_msk144 test_fst4w test_dxc test_crossmode test_skimalert test_route test_battery test_beacon test_heard test_rxgrp test_sntp test_cardcheck test_codeplug test_wwv test_ncdxf test_selcal test_ale test_dsc test_tq8

.PHONY: test clean test_tx_only_size $(LIB)

test_morse: test_morse.c ../include/shackbox_morse.h ../include/shackbox_cw.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_morse.c $(LIB) -lm -lpthread -ldl -o $@

test_lookup: test_lookup.c ../include/shackbox_lookup.h $(LIB)
	$(CC) -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -O2 -I../include \
		test_lookup.c $(LIB) -lm -lpthread -ldl -o $@

test_cw_sidetone: test_cw_sidetone.c ../include/shackbox_cw.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_cw_sidetone.c $(LIB) -lm -lpthread -ldl -o $@

test_wlcms: test_wlcms.c ../include/shackbox_winlink.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_wlcms.c $(LIB) -lm -lpthread -ldl -o $@

test_wlgw: test_wlgw.c ../include/shackbox_wlgw.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_wlgw.c $(LIB) -lm -lpthread -ldl -o $@
test_xara: test_xara.c ../include/shackbox_xara.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_xara.c $(LIB) -lm -lpthread -ldl -o $@

# Linked as the firmware links (unused sections dropped): a program that
# only sends must hold no receiver. Fails on any static of 4 kB or more.
test_tx_only: test_tx_only.c ../include/shackbox_olivia.h ../include/shackbox_jt65.h ../include/shackbox_jt9.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -ffunction-sections -fdata-sections -I../include \
		test_tx_only.c -Wl,--gc-sections $(LIB) -lm -lpthread -ldl -o $@

test_tx_only_size: test_tx_only
	./test_tx_only
	@big=$$(nm -S -t d --size-sort test_tx_only | awk '$$3 ~ /^[bBdD]$$/ && $$2 + 0 >= 4096'); \
	if [ -n "$$big" ]; then echo "FAIL transmit-only program holds big statics:"; echo "$$big"; exit 1; fi; \
	echo "PASS transmit-only program: no static of 4 kB or more"

test_beacon: test_beacon.c ../include/shackbox_beacon.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_beacon.c $(LIB) -lm -lpthread -ldl -o $@

test_ncdxf: test_ncdxf.c ../include/shackbox_ncdxf.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_ncdxf.c $(LIB) -lm -lpthread -ldl -o $@

test_p25t: test_p25t.c ../include/shackbox_p25t.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_p25t.c $(LIB) -lm -lpthread -ldl -o $@

test_p25p2: test_p25p2.c p25p2_frame.h ../include/shackbox_p25p2.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_p25p2.c $(LIB) -lm -lpthread -ldl -o $@

test_iax2: test_iax2.c ../include/shackbox_iax2.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_iax2.c $(LIB) -lm -lpthread -ldl -o $@
test_js8: test_js8.c ../include/shackbox_js8.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_js8.c $(LIB) -lm -lpthread -ldl -o $@

test_js8_inbox: test_js8_inbox.c ../include/shackbox_js8.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_js8_inbox.c $(LIB) -lm -lpthread -ldl -o $@

test_ale: test_ale.c ../include/shackbox_ale.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_ale.c $(LIB) -lm -lpthread -ldl -o $@

test_dsc: test_dsc.c ../include/shackbox_dsc.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_dsc.c $(LIB) -lm -lpthread -ldl -o $@

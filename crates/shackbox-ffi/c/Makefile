# Host test of the C interface. OPEN705 points at a clone of Open705.
OPEN705 ?= ../../../../Open705
ROOT    := ../../..
LIB     := $(ROOT)/target/release/libshackbox_modes.a

test: test_host test_wspr test_ft8 test_rtty test_hell test_fmhell test_vara_rx test_ardop test_psk test_acars test_sat test_sstv test_contest test_emergency test_fx25 test_il2p test_olivia test_skim test_wefax test_jt65 test_jt9 test_sideband test_dstar test_voicemem test_g3ruh test_bpsk1200 test_aprsfreq test_ft8pick test_rptdir test_ascope test_p25t
	./test_host
	./test_wspr
	./test_ft8
	./test_rtty
	./test_hell
	./test_fmhell
	./test_vara_rx
	./test_ardop
	./test_psk
	./test_acars
	./test_sat
	./test_sstv
	./test_contest
	./test_emergency
	./test_fx25
	./test_il2p
	./test_olivia
	./test_skim
	./test_wefax
	./test_dstar
	./test_voicemem
	./test_jt65
	./test_jt9
	./test_sideband
	./test_g3ruh
	./test_bpsk1200
	./test_aprsfreq
	./test_ft8pick
	./test_rptdir
	./test_ascope
	./test_p25t

$(LIB):
	cd $(ROOT) && cargo build --release -p shackbox-ffi

test_host: test_host.c aprs_mode.c ../include/shackbox_aprs.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include -I$(OPEN705)/src/modes \
		test_host.c aprs_mode.c $(LIB) -lm -lpthread -ldl -o $@

test_wspr: test_wspr.c wspr_mode.c ../include/shackbox_wspr.h $(LIB)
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

test_jt65: test_jt65.c ../include/shackbox_jt65.h ../include/shackbox_rxmode.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_jt65.c $(LIB) -lm -lpthread -ldl -o $@

test_jt9: test_jt9.c ../include/shackbox_jt9.h ../include/shackbox_rxmode.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_jt9.c $(LIB) -lm -lpthread -ldl -o $@

test_psk: test_psk.c ../include/shackbox_psk.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_psk.c $(LIB) -lm -lpthread -ldl -o $@

test_sat: test_sat.c ../include/shackbox_sat.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_sat.c $(LIB) -lm -lpthread -ldl -o $@

test_sstv: test_sstv.c ../include/shackbox_sstv.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_sstv.c $(LIB) -lm -lpthread -ldl -o $@

test_contest: test_contest.c ../include/shackbox_contest.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_contest.c $(LIB) -lm -lpthread -ldl -o $@

test_emergency: test_emergency.c ../include/shackbox_emergency.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_emergency.c $(LIB) -lm -lpthread -ldl -o $@

test_fx25: test_fx25.c ../include/shackbox_fx25.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_fx25.c $(LIB) -lm -lpthread -ldl -o $@

test_il2p: test_il2p.c ../include/shackbox_il2p.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_il2p.c $(LIB) -lm -lpthread -ldl -o $@

test_olivia: test_olivia.c ../include/shackbox_olivia.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_olivia.c $(LIB) -lm -lpthread -ldl -o $@

test_skim: test_skim.c ../include/shackbox_skim.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_skim.c $(LIB) -lm -lpthread -ldl -o $@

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

test_rptdir: test_rptdir.c ../include/shackbox_rptdir.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_rptdir.c $(LIB) -lm -lpthread -ldl -o $@

test_ascope: test_ascope.c ../include/shackbox_ascope.h $(LIB)
	$(CC) -std=c11 -D_DEFAULT_SOURCE -Wall -Wextra -Werror -O2 -I../include \
		test_ascope.c $(LIB) -lm -lpthread -ldl -o $@

clean:
	rm -f test_host test_wspr test_ft8 test_rtty test_hell test_fmhell test_vara_rx test_ardop test_psk test_acars test_sat test_sstv test_contest test_emergency test_fx25 test_il2p test_olivia test_skim test_wefax test_jt65 test_jt9 test_sideband test_dstar test_voicemem test_g3ruh test_bpsk1200 test_aprsfreq test_ft8pick test_rptdir test_ascope test_p25t

.PHONY: test clean $(LIB)

test_p25t: test_p25t.c ../include/shackbox_p25t.h $(LIB)
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -I../include \
		test_p25t.c $(LIB) -lm -lpthread -ldl -o $@

/* SET > Function > Transmit and Max TX Power (Bruce, 2026-12-16): the
 * settings' two bytes to and from tx_guard (drivers/tx_guard.h), which
 * does the checking. These only set values: nothing here keys, or can
 * key, the transmitter. Host-tested (tests/test_tx_enable.c). */
#ifndef TX_ENABLE_H
#define TX_ENABLE_H

#include "settings.h"

/* the saved settings into tx_guard, at start: Transmit OFF whatever the
 * file holds, until tx_enable_remember; Max TX Power the file's percentage
 * 1..100, else TX_GUARD_MAX_POWER_DEFAULT (100 %); the battery's 1..50,
 * else 50 */
void tx_enable_load(const struct settings *s);
/* ShackBox's own start (app/main.c card_ready) alone, the last of what
 * tx_guard is told there: Transmit as the operator left it (Bruce,
 * 2026-12-26), ON only for exactly TXG_SAVED_ON (tx_guard_enabled_of).
 * Without a card or a good file the settings are the defaults: OFF. It
 * keys nothing, and until the first touch since the start only the PTT and
 * the key can (tx_guard.h). BOOT.BIN and the card apps never call it. */
void tx_enable_remember(const struct settings *s);
/* the menu row Transmit chosen: OFF <-> ON, into tx_guard and @s (the
 * caller saves @s). ON is saved as "left ON" only with a hand on the radio
 * in the last TX_ENABLE_HAND_MS; turned on by the console's injected touch
 * it is OFF again at the next start */
#define TX_ENABLE_HAND_MS 3000
void tx_enable_toggle(struct settings *s);
/* SET > Function > TX Delay (tx_guard.h TXG_DLY_*): the saved step of
 * @group, 0 (OFF) .. 5 (30 ms); the row chosen: the next, round, into
 * tx_guard and @s; its value, "OFF" or "10 ms" */
int tx_enable_delay_of(const struct settings *s, int group);
void tx_enable_next_delay(struct settings *s, int group);
void tx_enable_delay_text(int group, char *t, int size);
/* the menu row Max TX Power chosen: the next of 1 2 5 10 25 50 100 %,
 * round, into tx_guard and @s */
void tx_enable_next_max(struct settings *s);
/* the menu row Max TX Power (battery) chosen: the next of 1 2 5 10 25 50 %
 * (50 % is 5 W, the most on the battery), round, into tx_guard and @s; and
 * its value, "50%", or "50% (10% max)" when something holds it lower */
void tx_enable_next_batt(struct settings *s);
void tx_enable_batt_text(char *t, int size);
/* SET > Function > Auto TX minutes (Bruce, 2026-12-23, #109): the
 * automatic-transmit watchdog's minutes (tx_guard_auto_min). The saved
 * byte as minutes: 1..60 as it is, anything else (0: files before it, a
 * reset) the default, TX_GUARD_AUTO_MIN_DEFAULT (0, OFF). tx_enable_load puts
 * it into tx_guard at every start. */
int tx_enable_auto_of(int saved);
/* the menu row Auto TX minutes chosen: the next of OFF 1 2 3 5 10 15 20 30 45
 * 60, round, into tx_guard and @s (the caller saves @s) */
void tx_enable_next_auto(struct settings *s);
/* the row's value: "10 min", "OFF" */
void tx_enable_auto_text(char *t, int size);
/* the rows' values: "OFF" / "ON"; "100%", or "50% (1% max)" when the
 * ceiling in force is lower (on the battery, the 4 m bench check, a TXCAP
 * bench build) */
void tx_enable_text(char *t, int size);
void tx_enable_max_text(char *t, int size);

/* -- the hand-over to an app (lib/handover.h; Bruce, 2026-12-23, #109):
 * SET > Function > Transmit and TX on Test FPGA as the operator left them
 * in ShackBox go with the app (XARA.BIN, FREEDV.BIN), in RAM only, and only
 * for that one start of the app: it never takes the file's byte. Every other check still holds in the app (tx_guard, the bench
 * locks, unlocked again on the app's own USB console). */
#define TX_CARRY_ON   1                 /* = HANDOVER_TX_ON */
#define TX_CARRY_FPGA 2                 /* = HANDOVER_TX_FPGA */
#define TX_CARRY_CP   4                 /* = HANDOVER_TX_CP: the radio is on a code plug channel */
/* ShackBox, at the hand-over: TX_CARRY_ON if Transmit is ON, TX_CARRY_FPGA
 * if transmit on the test FPGA is allowed now, TX_CARRY_CP if the radio is
 * on a code plug channel; 0 none */
int tx_enable_carry(void);
/* the app, once the card is read: as tx_enable_load (Transmit OFF, Max TX
 * Power saved), then Transmit ON only if @carried has TX_CARRY_ON, and, with
 * TX_CARRY_CP, only if the channel is known here (app/cp_kit.h, first) */
void tx_enable_load_carried(const struct settings *s, int carried);
/* the app, once its test FPGA is running (tx_guard_test_fpga(1), which
 * refuses it again): allowed only if @carried has TX_CARRY_FPGA. 1 if
 * allowed by it */
int tx_enable_fpga_carried(int carried);

#endif

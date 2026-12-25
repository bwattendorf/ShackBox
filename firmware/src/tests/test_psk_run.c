/* PSK.BIN's receiver (apps/psk/psk_run.c on apps/rxkit/dig_app.c): PSK31
 * through the whole path, the 16 kHz feed, the half-band filter, the
 * decoder, the text; the AFC on the signal; what is set again and what
 * starts afresh; a tuning refused is said; the audio let go of at the
 * end. As it was tested in ShackBox's dig_rx.c. Receive only. */
#include <string.h>
#include "rtos.h"
#include "tx_guard.h"
#include "psk_gen.h"
#include "../tests/host/psk_gen.c"
#include "../app/dig_half.c"
#include "../app/dig_text.c"
#include "../apps/rxkit/dig_app.c"
#undef LOG_TAG
#include "../apps/psk/psk_run.c"

/* the radio kit */
static void (*take)(int16_t);
int kit_rx_get(int r, struct kit_rx *out) { return r ? -1 : 0; }
int kit_rx_audio(int r, void (*t)(int16_t))
{
    CHECK_EQ(r, KIT_RX_MAIN);
    take = t;
    return 0;
}

int main(void)
{
    static const char sent[] = "CQ CQ de W1BAW k\n";
    struct dig_psk_cfg pc = { 0, 1006, 1, 30, 1 };
    struct dig_rx_status s;
    struct psk_gen g;
    static char got[DIG_TEXT_N + 1];
    int why, n = 0;

    CHECK_EQ(dig_app_start(), 0);
    CHECK_EQ(host_tasks_run(2), 1);
    CHECK(take == 0);                   /* nothing until the page asks */
    dig_rx_psk(&pc);
    CHECK_EQ(host_tasks_run(2), 1);
    CHECK(take == dig_rx_sample);
    psk_gen_init(&g, 16000, 31.25, 1000, 8000, sent, 64);
    for (int i = 0; i < 50 * 8; i++) {
        for (int j = 0; j < 320; j++)
            take((int16_t)psk_gen_next(&g));
        host_tasks_run(1);
    }
    dig_rx_text(got, sizeof got, 0);
    CHECK(strstr(got, "CQ CQ de W1BAW k") != 0);
    dig_rx_status(&s);
    CHECK_EQ(s.mode, DIG_PSK);
    CHECK_EQ(s.bad, 0);
    CHECK(s.signal && s.psk_quality > 90);
    CHECK(s.psk_centihz > 99970 && s.psk_centihz < 100030);
    CHECK_EQ(s.lost, 0);
    pc.afc = 0;                         /* the AFC off and on: the tuning stays where it had it */
    dig_rx_psk(&pc);
    host_tasks_run(2);
    pc.afc = 1;
    dig_rx_psk(&pc);
    host_tasks_run(2);
    dig_rx_status(&s);
    CHECK(s.psk_centihz > 99970 && s.psk_centihz < 100030);
    pc.tune++;                          /* a new tuning: back to 1006 */
    dig_rx_psk(&pc);
    host_tasks_run(2);
    dig_rx_status(&s);
    CHECK_EQ(s.psk_centihz, 100600);
    pc.hz = -1;                         /* refused, and said */
    pc.tune++;
    dig_rx_psk(&pc);
    host_tasks_run(2);
    dig_rx_status(&s);
    CHECK_EQ(s.bad, 1);
    pc.hz = 1006;
    pc.tune++;
    dig_rx_psk(&pc);
    host_tasks_run(2);
    dig_rx_status(&s);
    CHECK_EQ(s.bad, 0);
    dig_rx_off();
    host_tasks_run(2);
    CHECK(take == 0);
    dig_rx_status(&s);
    CHECK_EQ(s.mode, DIG_OFF);

    for (int i = 0; i < TXG_SRC_N; i++)
        n += (int)tx_guard_refusals(i, &why);
    CHECK_EQ(n, 0);
    CHECK_EQ(tx_guard_keyed_src(), -1);
    return check_done("psk_run");
}

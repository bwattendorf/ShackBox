/* The template app (apps/template, docs/MAKE_AN_APP.md): its level meter on
 * made-up audio, and that the transmit gate (drivers/tx_guard.c, linked)
 * never sees a request, a key-up or a refusal from it. Copy this with the
 * app: a receive-only app's test must show the same. */
#include "host.h"
#include "tx_guard.h"
#include "../apps/template/level.c"

static void feed(int amp, int n)
{
    for (int i = 0; i < n; i++)
        level_sample((int16_t)(i & 1 ? amp : -amp));    /* a square wave: its RMS is @amp */
}

int main(void)
{
    static const struct { int amp, want; } levels[] = {
        { 32767, 0 }, { 16384, -6 }, { 8192, -12 }, { 3277, -20 }, { 1036, -30 }, { 328, -40 },
    };
    int why, n = 0;

    CHECK_EQ(level_db(), LEVEL_NONE);                   /* nothing heard: said, not 0 dB */
    feed(1000, LEVEL_BLOCK - 1);
    CHECK_EQ(level_db(), LEVEL_NONE);
    for (unsigned i = 0; i < sizeof levels / sizeof levels[0]; i++) {
        level_reset();
        feed(levels[i].amp, LEVEL_BLOCK);
        CHECK(level_db() >= levels[i].want - 1 && level_db() <= levels[i].want + 1);
    }
    feed(0, LEVEL_BLOCK);
    CHECK_EQ(level_db(), -96);                          /* silence */
    level_reset();
    for (int i = 0; i < LEVEL_BLOCK; i++)
        level_sample(-32768);                           /* the loudest there is: no overflow */
    CHECK_EQ(level_db(), 0);
    CHECK_EQ(level_samples(), LEVEL_BLOCK);

    for (int s = 0; s < TXG_SRC_N; s++)
        n += (int)tx_guard_refusals(s, &why);
    CHECK_EQ(n, 0);
    CHECK_EQ(tx_guard_keyed_src(), -1);
    return check_done("template");
}

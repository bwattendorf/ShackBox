/* keyer: what the paddle sends. dsp/keyer.c itself, run sample by sample:
 * paddle presses in ms go in, the elements its envelope makes come out
 * as dots and dashes. Side tone only, and with BK-IN while the
 * transmitter comes up 60 ms after the press (radio.c tx_on). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host.h"
#include "../dsp/keyer.h"

/* a check that says what came out */
#define SAYS(c, ...) do { \
    int ok_ = (c); \
    if (!ok_) { \
        printf(__VA_ARGS__); \
        printf("\n"); \
    } \
    CHECK(ok_); \
} while (0)

struct press { int ms, p; };            /* from @ms the paddle is @p: 1 dot, 2 dash, 3 both */

static char sent[64];
static int down_ms[64], downs;

static void set(int type, int iambic_b, int bkin, int wpm)
{
    const int v[10] = { wpm, type, iambic_b, 30, 4, 50, 600, bkin, 75, 1 };

    keyer_config(9 << 16);              /* off: what came before forgotten */
    keyer_paddle(0);
    for (int s = 0; s < 48000; s++)
        keyer_frame(0);
    for (int i = 0; i < 10; i++)
        keyer_config(i << 16 | v[i]);
}

/* @e's presses over @ms; the transmit bit on from @tx ms (-1 never) */
static const char *play(const struct press *e, int n, int ms, int tx, int wpm)
{
    int run = 0, i = 0;

    downs = 0;
    for (int t = 0; t < ms; t++) {
        while (i < n && e[i].ms <= t)
            keyer_paddle(e[i++].p);
        for (int s = 0; s < 48; s++) {
            if (keyer_frame(tx >= 0 && t >= tx) >= 0.5f) {
                run++;
            } else if (run) {
                if (downs < 63) {
                    down_ms[downs] = run / 48;
                    sent[downs++] = run / 48 > 2 * 1200 / wpm ? '-' : '.';
                }
                run = 0;
            }
        }
    }
    sent[downs] = 0;
    return sent;
}

#define SENDS(name, type, b, bkin, tx, want, ...) do { \
    static const struct press e_[] = { __VA_ARGS__ }; \
    set(type, b, bkin, 20); \
    play(e_, sizeof e_ / sizeof e_[0], 1500, tx, 20); \
    SAYS(!strcmp(sent, want), "%s: sent \"%s\", not \"%s\"", name, sent, want); \
} while (0)

int main(void)
{
    static const int wpm[] = { 6, 13, 20, 35, 48, 60 };

    /* 20 WPM: a dot 60 ms */
    for (int b = 0; b < 2; b++) {
        SENDS("a dot's tap", 0, b, 0, -1, ".", { 5, 1 }, { 35, 0 });
        SENDS("a dot let go in its space", 0, b, 0, -1, ".", { 5, 1 }, { 85, 0 });
        SENDS("a dot let go late in its space", 0, b, 0, -1, ".", { 5, 1 }, { 115, 0 });
        SENDS("a dot let go in its space, the contact bouncing", 0, b, 0, -1, ".",
              { 5, 1 }, { 85, 0 }, { 87, 1 }, { 89, 0 });
        SENDS("a dash let go in its space", 0, b, 0, -1, "-", { 5, 2 }, { 205, 0 });
        SENDS("a dot held for three", 0, b, 0, -1, "...", { 5, 1 }, { 295, 0 });
        SENDS("a squeeze let go in the dash", 0, b, 0, -1, b ? ".-." : ".-", { 5, 1 }, { 15, 3 }, { 205, 0 });
        SENDS("N", 0, b, 0, -1, "-.", { 5, 2 }, { 100, 3 }, { 150, 1 }, { 270, 0 });
    }
    SENDS("a dot pressed anew in the space", 0, 1, 0, -1, "..", { 5, 1 }, { 40, 0 }, { 75, 1 }, { 95, 0 });

    /* BK-IN: pressed before the transmitter is up */
    SENDS("BK-IN: E", 0, 1, 1, 60, ".", { 0, 1 }, { 30, 0 });
    SENDS("BK-IN: A", 0, 1, 1, 60, ".-", { 0, 1 }, { 30, 3 }, { 60, 2 }, { 100, 0 });
    SENDS("BK-IN: N, the dash first", 0, 1, 1, 60, "-.", { 0, 2 }, { 30, 3 }, { 60, 1 }, { 100, 0 });
    SENDS("BK-IN: C, the dash first", 0, 1, 1, 60, "-.-.", { 0, 2 }, { 30, 3 }, { 480, 0 });
    SENDS("BK-IN: squeezed at once, a dot first", 0, 1, 1, 60, ".-", { 0, 3 }, { 30, 0 });

    /* BK-IN refused (Transmit OFF): nothing of it in a later transmission */
    for (int p = 1; p < 4; p++) {
        struct press e[2] = { { 0, p }, { 30, 0 } };
        int k = 0;

        set(0, 1, 1, 20);
        play(e, 2, 1500, -1, 20);
        for (int s = 0; s < 48000; s++)
            k += keyer_frame(1) > 0.0f;
        SAYS(!k, "paddle %d refused, then %d samples of key in a later transmission", p, k);
    }

    for (unsigned i = 0; i < sizeof wpm / sizeof wpm[0]; i++) {
        struct press e[1] = { { 5, 3 } };
        int dot = 57600 / wpm[i] / 48;

        set(0, 1, 0, wpm[i]);
        play(e, 1, 12 * dot + 20, -1, wpm[i]);
        SAYS(downs >= 2 && abs(down_ms[0] - dot) <= 1 && abs(down_ms[1] - 3 * dot) <= 2,
              "%d WPM: a dot %d ms, a dash %d", wpm[i], down_ms[0], down_ms[1]);
    }

    SENDS("bug: dots by itself", 1, 1, 0, -1, "...", { 5, 1 }, { 290, 0 });
    SENDS("bug: the dash by hand", 1, 1, 0, -1, "-", { 5, 2 }, { 305, 0 });
    SAYS(abs(down_ms[0] - 300) <= 1, "bug: the dash held 300 ms is %d", down_ms[0]);
    SENDS("straight key", 2, 1, 0, -1, "-", { 5, 1 }, { 255, 0 });
    SAYS(abs(down_ms[0] - 250) <= 1, "straight key held 250 ms is %d", down_ms[0]);
    SENDS("straight key: the ring is not looked at", 2, 1, 0, -1, "", { 5, 2 }, { 255, 0 });
    return check_done("test_keyer");
}

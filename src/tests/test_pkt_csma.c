/* pkt_csma: the packet link's channel access (app/pkt_csma.c): never keys
 * while the channel is busy (DCD: the squelch open or a frame heard just
 * now), p-persistence on slot times once it is clear (the KISS TNC's
 * persist and slottime, AX.25 2.2's channel access), nothing without
 * frames waiting. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../app/pkt_csma.c"

/* never while busy, whatever the pattern */
static void never_busy(void)
{
    struct pkt_csma c;
    uint32_t r = 12345;
    int keyed = 0, bad = 0, busy = 1;

    pkt_csma_init(&c, PKT_PERSIST, PKT_SLOT_MS, 7);
    for (int i = 0; i < 200000; i++) {
        if (i % 50 == 0) {              /* a new half second: busy three times in four */
            r ^= r << 13, r ^= r >> 17, r ^= r << 5;
            busy = (r >> 8) % 4 != 0;
        }
        if (pkt_csma_poll(&c, busy, 1, 10)) {
            keyed++;
            bad += busy;
        }
    }
    CHECK_EQ(bad, 0);
    CHECK(keyed > 0);
}

/* nothing to send: never */
static void nothing_waiting(void)
{
    struct pkt_csma c;
    int keyed = 0;

    pkt_csma_init(&c, 255, PKT_SLOT_MS, 1);
    for (int i = 0; i < 10000; i++)
        keyed += pkt_csma_poll(&c, 0, 0, 10);
    CHECK_EQ(keyed, 0);
}

/* p 255: at the first slot once clear; busy first: only after it clears */
static void persist_all(void)
{
    struct pkt_csma c;
    int t = 0;

    pkt_csma_init(&c, 255, 100, 1);
    for (t = 0; t < 2000; t += 10)
        CHECK_EQ(pkt_csma_poll(&c, 1, 1, 10), 0);
    for (t = 0; t < 1000 && !pkt_csma_poll(&c, 0, 1, 10); t += 10)
        ;
    CHECK(t >= 90 && t <= 110);         /* one slot after it cleared */
}

/* p 63 of 256: about one slot in four; the mean wait some slots */
static void persist_quarter(void)
{
    struct pkt_csma c;
    long total = 0;
    int n = 0;

    pkt_csma_init(&c, 63, 100, 99);
    for (int k = 0; k < 2000; k++) {
        int t = 0;

        while (!pkt_csma_poll(&c, 0, 1, 10) && t < 100000)
            t += 10;
        total += t;
        n++;
    }
    printf("p 63/256, slot 100 ms: mean wait %ld ms\n", total / n);
    CHECK(total / n > 250 && total / n < 600);  /* 4 slots expected, the first included */
}

/* busy in the middle of a wait: starts the wait again */
static void busy_restarts(void)
{
    struct pkt_csma c;

    pkt_csma_init(&c, 255, 100, 1);
    CHECK_EQ(pkt_csma_poll(&c, 0, 1, 50), 0);
    CHECK_EQ(pkt_csma_poll(&c, 1, 1, 40), 0);   /* busy */
    CHECK_EQ(pkt_csma_poll(&c, 0, 1, 50), 0);   /* clear again: a full slot from now */
    CHECK_EQ(pkt_csma_poll(&c, 0, 1, 40), 0);
    CHECK_EQ(pkt_csma_poll(&c, 0, 1, 10), 1);
    /* after keying, the next wait starts afresh */
    CHECK_EQ(pkt_csma_poll(&c, 0, 1, 10), 0);
}

/* the frames-heard DCD: busy for PKT_DCD_HOLD_MS after a frame */
static void dcd(void)
{
    CHECK_EQ(pkt_dcd(0, 0, PKT_DCD_HOLD_MS + 1), 0);
    CHECK_EQ(pkt_dcd(1, 0, PKT_DCD_HOLD_MS + 1), 1);   /* the squelch open */
    CHECK_EQ(pkt_dcd(0, 1, 0), 1);                      /* a frame being heard */
    CHECK_EQ(pkt_dcd(0, 0, PKT_DCD_HOLD_MS), 1);       /* a frame just now */
}

int main(void)
{
    never_busy();
    nothing_waiting();
    persist_all();
    persist_quarter();
    busy_restarts();
    dcd();
    return check_done("test_pkt_csma");
}

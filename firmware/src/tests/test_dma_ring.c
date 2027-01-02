/* drivers/dma_ring.h: a DMA filling a ring and a reader held up now and
 * then: every word read once and in order while the pause fits the ring,
 * left out as a whole when it does not */
#include <string.h>
#include "host.h"
#include "../drivers/dma_ring.h"

#define A_MS 96                         /* words a millisecond, as SSIF3's */

static uint32_t mem[65536];
static uint32_t half, ring, wrote, halves, armed_to, rd;
static int stopped;

/* the DMA for @ms, the next half armed each millisecond if @arm */
static void run(int ms, int arm)
{
    while (ms-- > 0) {
        for (int i = 0; i < A_MS && !stopped; i++) {
            mem[wrote % ring] = wrote;
            wrote++;
            if (wrote % half == 0 && wrote == armed_to)
                stopped = 1;            /* the next half was not armed */
        }
        if (arm && !stopped && armed_to - wrote <= half) {
            armed_to += half;
            halves++;
        }
    }
}

static void begin(uint32_t words, uint32_t at)
{
    ring = words;
    half = words / 2;
    wrote = rd = at;                    /* a multiple of the ring */
    halves = at / half;
    armed_to = at + 2 * half;
    stopped = 0;
}

/* read what is there: the words taken, -1 left out */
static int turn(uint32_t most, uint32_t chunk)
{
    uint32_t at = dma_ring_at(halves, wrote % ring, half);
    int n;

    CHECK_EQ(at, wrote);
    n = dma_ring_take(rd, at, most, chunk);
    if (n < 0) {
        rd = at;
        return -1;
    }
    for (int i = 0; i < n; i++, rd++)
        if (mem[rd % ring] != rd) {
            CHECK_EQ(mem[rd % ring], rd);
            return n;
        }
    return n;
}

/* the log's line for a reader that came late: a scan drawing on the screen
 * is late several times a second for hours, and the log goes to the card */
static void late_reads(void)
{
    struct dma_late l = { 0 };
    int said = 0;

    /* never late: nothing to say */
    for (int i = 0; i < 100000; i++)
        said += dma_late(&l, 10, 85, 0);
    CHECK_EQ(said, 0);
    CHECK_EQ(l.times, 0);
    /* late, nothing lost, ten hours of it: said once, all counted */
    CHECK(!dma_late(&l, 85, 85, 0));
    CHECK(dma_late(&l, 91, 85, 0));
    CHECK_EQ(l.times, 1);
    CHECK_EQ(l.longest, 91);
    for (int i = 0; i < 360000; i++)
        said += dma_late(&l, i == 7 ? 120 : 100, 85, 0);
    CHECK_EQ(said, 0);
    CHECK_EQ(l.times, 360001);
    CHECK_EQ(l.longest, 120);
    CHECK_EQ(l.lost, 0);
    /* words left out are a loss: said at once, though late was said before */
    CHECK(dma_late(&l, 700, 85, 1));
    CHECK_EQ(l.lost, 1);
    /* ... and one after the other all the time, a line a minute at the most */
    for (int i = 0; i < 600; i++)
        said += dma_late(&l, 1000, 85, 1);
    CHECK_EQ(said, 10);
    CHECK_EQ(l.lost, 601);
    /* one lost in that minute is told when it is over, late or not */
    CHECK(!dma_late(&l, 1000, 85, 1));
    for (int i = said = 0; i < 12000; i++)
        said += dma_late(&l, 10, 85, 0);
    CHECK_EQ(said, 1);
    /* a loss with no pause before it (the DMA stopped) too */
    l = (struct dma_late){ 0 };
    CHECK(dma_late(&l, 0, 85, 1));
    CHECK_EQ(l.times, 0);
}

int main(void)
{
    static const int pauses[] = { 10, 84, 86, 170, 341, 342, 400, 500, 600, 660 };

    /* the page drawn for so long, the next half armed meanwhile: nothing lost */
    for (unsigned k = 0; k < sizeof pauses / sizeof pauses[0]; k++)
        for (int off = 0; off < 700; off += 37) {
            begin(65536, 0);
            for (int t = 0; t < off; t += 10) {
                run(10, 1);
                CHECK(turn(65536 - 1024, 16384) >= 0);
            }
            run(pauses[k], 1);
            for (int t = 0; t < 8; t++) {       /* caught up in a few turns, a part at a time */
                int n = turn(65536 - 1024, 16384);

                CHECK(n >= 0 && n <= 16384);
                run(1, 1);
            }
            CHECK(!stopped && wrote - rd <= 2 * A_MS);
        }
    /* longer than the ring: left out, and right again from there */
    begin(65536, 0);
    run(100, 1);
    turn(65536 - 1024, 65536);
    run(900, 1);
    CHECK_EQ(turn(65536 - 1024, 16384), -1);
    run(10, 1);
    CHECK_EQ(turn(65536 - 1024, 16384), 10 * A_MS);
    /* the small ring the card apps have, armed by the reader alone: 85 ms at
     * most, as it always was */
    begin(8192, 0);
    run(100, 0);
    CHECK(stopped);
    /* the count goes over 2^32 (12 hours) */
    begin(65536, 0xFFFF0000u);
    for (int t = 0; t < 200; t++) {
        run(10, 1);
        CHECK_EQ(turn(65536 - 1024, 16384), 10 * A_MS);
    }
    CHECK(wrote < 0x1000000u);
    late_reads();
    return check_done("test_dma_ring");
}

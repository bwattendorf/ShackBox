/* drivers/play_lead.h: a transmission's samples made as the microphone's
 * come, the task that makes them held up now and then: no hole while the
 * wait fits the lead, and the lead back afterwards */
#include "host.h"
#include "../drivers/play_lead.h"

#define RING 16384
#define MS   96

/* @held ms without the task, every 200 ms, else a batch each 10 ms: the holes */
static int holes(int tx, int held)
{
    uint32_t dma = 0, wr = 0, lead;
    int n = 0, first = 1, waited = 0;

    for (int t = 0; t < 4000; t += 10) {
        dma += 10 * MS;
        waited += 10;
        if (t % 200 >= 100 && t % 200 < 100 + held)
            continue;
        switch (play_lead((wr - dma) & (RING - 1), first, tx, &lead)) {
        case PLAY_RESET:
            n++;                        /* fall through */
        case PLAY_OVER:
            wr = dma + lead;
        }
        wr += (uint32_t)waited * MS;    /* what waited is made now */
        waited = first = 0;
    }
    return n;
}

int main(void)
{
    uint32_t lead;

    CHECK_EQ(holes(1, 0), 0);
    CHECK_EQ(holes(1, 20), 0);
    CHECK_EQ(holes(1, 50), 0);          /* a page's drawing shared with it */
    CHECK(holes(1, 90) > 0);            /* longer than the lead: seen, and counted */
    CHECK(holes(0, 50) > 0);            /* what a transmission had before */
    CHECK_EQ(play_lead(0, 1, 0, &lead), PLAY_OVER);
    CHECK_EQ(lead, 20 * MS);            /* sound is heard no later than before */
    CHECK_EQ(play_lead(0, 1, 1, &lead), PLAY_OVER);
    CHECK_EQ(lead, 60 * MS);
    CHECK_EQ(play_lead(RING - 10, 0, 1, &lead), PLAY_RESET);        /* overtaken */
    return check_done("test_play_lead");
}

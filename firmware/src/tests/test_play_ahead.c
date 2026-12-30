/* play_ahead.h: the sound still to be sent: down to 0, and 0 from then on,
 * however seldom it is looked at, also over the ticks' wrap. */
#include "host.h"
#include "../drivers/play_ahead.h"

#define T 5938u                         /* about ticks() a ms */

int main(void)
{
    static const uint32_t from[] = { 0, 1234567u, 0xFFFFFFFFu - 30 * T, 0x7FFFFFFFu - 30 * T, 0xFFFFFFFFu };

    for (unsigned k = 0; k < sizeof from / sizeof from[0]; k++)
        for (uint32_t ms = 1; ms <= 160; ms++)
            for (uint32_t every = 1; every <= 25; every += 3) {
                uint32_t end = play_end_at(from[k], ms * 96, T), t = 0;
                int was = play_left_ms(from[k], end, T);

                CHECK_EQ(was, (int)ms);
                while (play_left_ms(from[k] + t * T, end, T) > 0 && t < 1000)
                    t += every;
                CHECK(t >= ms && t < ms + every);       /* the first look after the end */
                for (uint32_t u = t; u < 3000; u += 170 - 3)
                    CHECK_EQ(play_left_ms(from[k] + u * T, end, T), 0);     /* never again */
            }
    {   /* an hour of nothing, looked at every 10 ms: still 0 */
        uint32_t end = play_end_at(0, 96 * 20, T), now = 0;

        for (long i = 0; i < 360000; i++) {
            now += 10 * T;
            end = play_end_keep(now, end, T);
            if (play_left_ms(now, end, T) != (i == 0 ? 10 : 0))
                CHECK(0);
        }
        CHECK_EQ(play_left_ms(now, end, T), 0);
    }
    return check_done("test_play_ahead");
}

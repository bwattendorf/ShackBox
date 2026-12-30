/* app/alert_tone.c: the call alert's beep ends by itself, keeps to its
 * level, starts and stops softly, and leaves the voice alone after it */
#include "host.h"
#include "../app/alert_tone.c"

int main(void)
{
    static int16_t x[ALERT_TONE_N + 500], y[ALERT_TONE_N + 500];
    struct alert_tone t;
    int peak = 0, jump = 0, loud = 0;

    alert_tone_start(&t);
    CHECK(alert_tone_on(&t));
    for (int i = 0; i < ALERT_TONE_N + 500; i += 100)
        alert_tone_add(&t, x + i, 100);
    CHECK(!alert_tone_on(&t));
    for (int i = 0; i < ALERT_TONE_N + 500; i++) {
        int v = x[i] < 0 ? -x[i] : x[i];

        peak = v > peak ? v : peak;
        loud += v > ALERT_TONE_PEAK / 2;
        if (i >= ALERT_TONE_N)
            CHECK_EQ(x[i], 0);
    }
    for (int i = 0; i < 5; i++)         /* soft at the start */
        jump = x[i] > jump ? x[i] : jump;
    CHECK(peak <= ALERT_TONE_PEAK && peak > ALERT_TONE_PEAK * 9 / 10);
    CHECK(jump < ALERT_TONE_PEAK / 4);
    CHECK(loud > ALERT_TONE_N / 3);     /* it is there to be heard */
    /* the pieces do not matter, and it is added to what is there */
    alert_tone_start(&t);
    for (int i = 0; i < ALERT_TONE_N + 500; i++)
        y[i] = 100;
    for (int i = 0; i < ALERT_TONE_N + 500; i += 1)
        alert_tone_add(&t, y + i, 1);
    for (int i = 0; i < ALERT_TONE_N + 500; i++)
        CHECK_EQ(y[i], x[i] + 100);
    /* a loud voice: held, never turned over */
    alert_tone_start(&t);
    for (int i = 0; i < ALERT_TONE_N; i++)
        y[i] = i & 1 ? 32000 : -32000;
    alert_tone_add(&t, y, ALERT_TONE_N);
    for (int i = 0; i < ALERT_TONE_N; i++)
        CHECK(i & 1 ? y[i] > 0 : y[i] < 0);
    /* the short ones: over in time, at their level, soft at both ends */
    for (int kind = ALERT_TONE_KEY; kind <= ALERT_TONE_PARTS; kind++)
        for (int level = 1; level <= 5; level++) {
            static const int len[] = { 0, 280, 960, 640, 1600, 1440 };
            int n = len[kind], top = ALERT_TONE_PEAK * level / 5;

            for (int i = 0; i < ALERT_TONE_N; i++)
                y[i] = 0;
            alert_tone_start_kind(&t, kind, level);
            for (int i = 0; i < ALERT_TONE_N; i += 80)
                alert_tone_add(&t, y + i, 80);
            CHECK(!alert_tone_on(&t));
            peak = 0;
            for (int i = 0; i < ALERT_TONE_N; i++) {
                int v = y[i] < 0 ? -y[i] : y[i];

                peak = v > peak ? v : peak;
                CHECK(i < n || !v);
            }
            CHECK(peak <= top && peak > top * 8 / 10);
            CHECK(y[1] < top / 4 && y[n - 1] < top / 4);
        }
    return check_done("test_alert_tone");
}

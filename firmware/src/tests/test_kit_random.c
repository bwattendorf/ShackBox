/* Random bytes for a key (apps/kit/kit_random.c): the module's or none at
 * all, never weaker ones. The source is the test's here. */
#include <string.h>
#include "host.h"
#include "../apps/kit/kit_random.c"

static int answer, mode, asked_n, asked;
static uint32_t asked_ms;
static uint32_t lfsr = 0x12345678;

static uint32_t next(void)
{
    lfsr = lfsr * 1664525u + 1013904223u;
    return lfsr;
}

enum { GOOD, ZEROS, ALIKE, REPEATS, AGAIN, WORD_TWICE };
int kit_random_source(uint8_t *out, int n, uint32_t ms)
{
    static uint8_t last[64];

    asked++;
    asked_n = n;
    asked_ms = ms;
    for (int i = 0; i < n; i += 4) {
        uint32_t v = next();

        memcpy(out + i, &v, 4);
    }
    if (mode == ZEROS)
        memset(out, 0, (unsigned)n);
    if (mode == ALIKE)
        memset(out, 0xA5, (unsigned)n);
    if (mode == REPEATS)
        memcpy(out + 32, out, 32);              /* the same block twice in one answer */
    if (mode == AGAIN)
        memcpy(out, last, sizeof last);         /* the last answer again */
    if (mode == WORD_TWICE)
        memcpy(out + 40, out + 4, 4);           /* a word stuck for one reading */
    memcpy(last, out, sizeof last);
    return answer;
}

static int zeros(const uint8_t *b, int n)
{
    while (n--)
        if (b[n])
            return 0;
    return 1;
}

int main(void)
{
    uint8_t a[KIT_RANDOM_MAX], b[KIT_RANDOM_MAX];

    CHECK_EQ(kit_random(a, 32), KIT_RANDOM_OK);
    CHECK_EQ(asked_n, KIT_RANDOM_LOOK);
    CHECK_EQ(asked_ms, KIT_RANDOM_MS);
    CHECK_EQ(kit_random(b, 32), KIT_RANDOM_OK);
    CHECK(!zeros(a, 32) && !zeros(b, 32) && memcmp(a, b, 32));

    /* what is not plainly random: refused, and nothing of it handed on */
    for (mode = ZEROS; mode <= WORD_TWICE; mode++) {
        memset(a, 0x55, sizeof a);
        CHECK_EQ(kit_random(a, 32), KIT_RANDOM_SAME);
        CHECK(zeros(a, 32));
    }
    mode = GOOD;
    CHECK_EQ(kit_random(a, 16), KIT_RANDOM_OK);

    /* the source's own refusals: passed on, whatever it left in the buffer,
     * asked once each, no second way tried */
    for (answer = KIT_RANDOM_NO_MODULE; answer <= KIT_RANDOM_LATE; answer++) {
        int n = asked;

        memset(a, 0x55, sizeof a);
        CHECK_EQ(kit_random(a, 32), answer);
        CHECK(zeros(a, 32));
        CHECK_EQ(asked, n + 1);
    }
    answer = KIT_RANDOM_OK;

    /* more than one asking hands out, or none */
    asked = 0;
    CHECK(kit_random(a, 0) != KIT_RANDOM_OK);
    CHECK(kit_random(a, -1) != KIT_RANDOM_OK);
    CHECK_EQ(asked, 0);

    /* good ones are not refused by the look: 200,000 of them */
    asked = 0;
    for (int i = 0; i < 200000; i++)
        if (kit_random(a, 32) != KIT_RANDOM_OK)
            asked = -1000000;
    CHECK_EQ(asked, 200000);
    return check_done("test_kit_random");
}

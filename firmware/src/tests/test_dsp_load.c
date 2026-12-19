/* "dsp load": our SHARC program's load numbers (src/dsp/main.c load_avg,
 * load_max), its DB000026 and DB000027 answers, and the ARM's text for
 * them (drivers/dsp_load.c). */
#include "host.h"
#include "../drivers/dsp_load.c"

static int has(const char *s, const char *part)
{
    for (; *s; s++) {
        const char *a = s, *b = part;

        while (*b && *a == *b)
            a++, b++;
        if (!*b)
            return 1;
    }
    return 0;
}

/* The answers: each word's own tag gives its value, every other word -1 */
static void answers(void)
{
    static const uint32_t others[] = {
        0x1C3F0000u,            /* an S-meter */
        0x14050000u,            /* the COMP meter */
        0x00010C37u,            /* DB000025's codec answer */
        0x40000013u,            /* DB000069's audio state */
        0xF1445350u,            /* a version */
        0x10000000u,            /* the filler */
    };

    for (uint32_t v = 0; v <= DSP_LOAD_TOP; v = v * 3 + 1) {
        CHECK_EQ(dsp_load_answer(0x46000000u | v, DSP_LOAD_AVG), (long)v);
        CHECK_EQ(dsp_load_answer(0x47000000u | v, DSP_LOAD_MAX), (long)v);
        /* one's answer is not the other's */
        CHECK_EQ(dsp_load_answer(0x46000000u | v, DSP_LOAD_MAX), -1);
        CHECK_EQ(dsp_load_answer(0x47000000u | v, DSP_LOAD_AVG), -1);
    }
    for (unsigned i = 0; i < sizeof others / sizeof others[0]; i++) {
        CHECK_EQ(dsp_load_answer(others[i], DSP_LOAD_AVG), -1);
        CHECK_EQ(dsp_load_answer(others[i], DSP_LOAD_MAX), -1);
    }
    /* the debug words the ARM sends for them */
    CHECK_EQ(dsp_load_ask(DSP_LOAD_AVG), 0xDB000026u);
    CHECK_EQ(dsp_load_ask(DSP_LOAD_MAX), 0xDB000027u);
}

/* The share of a frame, rounded: from the definition, not a table */
static void shares(void)
{
    for (uint32_t v = 0; v <= DSP_LOAD_TOP; v = v * 2 + 7) {
        uint32_t p = dsp_load_percent(v);

        /* p is the nearest whole percent of v / DSP_LOAD_FRAME */
        CHECK((uint64_t)(2 * p - 1) * DSP_LOAD_FRAME <= (uint64_t)v * 200 || p == 0);
        CHECK((uint64_t)v * 200 < (uint64_t)(2 * p + 1) * DSP_LOAD_FRAME);
    }
    CHECK_EQ(dsp_load_percent(DSP_LOAD_FRAME), 100);
    CHECK_EQ(dsp_load_percent(DSP_LOAD_FRAME / 4), 25);
    CHECK_EQ(dsp_load_percent(DSP_LOAD_TOP) > dsp_load_percent(DSP_LOAD_TOP - DSP_LOAD_FRAME), 1);
}

static void text(void)
{
    char line[200], want[40];

    dsp_load_text(1280, 2560, line, sizeof line);
    format(want, sizeof want, "%u cycles", 1280u);
    CHECK(has(line, want));
    CHECK(has(line, "25%"));
    CHECK(has(line, "2560"));
    CHECK(has(line, "50%"));
    format(want, sizeof want, "%u", (unsigned)DSP_LOAD_FRAME);
    CHECK(has(line, want));
    /* a frame over its time is said so, with the lead it may use */
    dsp_load_text(1280, 3 * DSP_LOAD_FRAME, line, sizeof line);
    CHECK(has(line, "300%"));
    format(want, sizeof want, "%u", (unsigned)DSP_LOAD_LEAD);
    CHECK(has(line, want));
    /* past the lead the audio broke */
    dsp_load_text(1280, DSP_LOAD_LEAD + 1, line, sizeof line);
    CHECK(has(line, "lost"));
    dsp_load_text(1280, DSP_LOAD_LEAD, line, sizeof line);
    CHECK(!has(line, "lost"));
    /* the counters' top: "or more" */
    dsp_load_text(DSP_LOAD_TOP, DSP_LOAD_TOP, line, sizeof line);
    CHECK(has(line, "or more"));
    /* no answer, and no whole window yet */
    dsp_load_text(-1, -1, line, sizeof line);
    CHECK(has(line, "no answer"));
    dsp_load_text(0, 900, line, sizeof line);
    CHECK(has(line, "not measured yet"));
    CHECK(has(line, "900"));
    /* cut to the buffer, still ended */
    dsp_load_text(1280, 2560, line, 10);
    CHECK_EQ(strlen(line), 9);
}

int main(void)
{
    answers();
    shares();
    text();
    return check_done("test_dsp_load");
}

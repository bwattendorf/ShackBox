/* SET > Voice Modes (app/voice_set.c, app/voice_radio.c): each mode's AGC
 * and filter and NB / NR / notch kept as left and put back at start; the
 * page's requests; dPMR's page settings; and that nothing of it reaches
 * transmit.
 *
 * voice_radio.c runs here on a stand-in radio (below) with the settings
 * in RAM. The stand-in has no transmit function at all: this file would
 * not link if voice_set.c or voice_radio.c called one. */
#include <stddef.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "radio.h"
#include "settings.h"
volatile int radio_cp_hand;             /* radio.c's: a change by hand on a code plug channel */
#include "../app/voice_set.c"
#include "../apps/dpmr/dpmr_cfg.c"
#include "../app/voice_radio.c"
#include "../drivers/rx_dsp.c"

/* ------------------------------------------------- the stand-in radio */

struct radio_state radio;
volatile int radio_want_filter = -1, radio_want_agc = -1, radio_want_preamp = -1, radio_filter_before = -1;
volatile int radio_want_nb = -1, radio_want_nr = -1, radio_want_notch = -1;
int radio_wfm_mono;                     /* radio.c's: the 66 word's bit 1 */
volatile int radio_ssb_tbw = PASSBAND_TBW_MID;  /* radio.c's: SSB's 22 word's low byte */
volatile int radio_want_passband;       /* radio.c's: the passband words again */

/* tx_guard.c's: on the VFO, on a code plug channel, or one being set or left */
enum { CP_VFO, CP_ON, CP_BETWEEN };
static int cp_state;

int tx_guard_cp_settled(void)
{
    return cp_state != CP_BETWEEN;
}

/* radio_region.c's: decided (or not yet), the US plan or not */
static struct radio_region region = { .state = 1 };
static int region_us = 1;

const struct radio_region *radio_region_get(void)
{
    return &region;
}

int radio_region_us(void)
{
    return region_us;
}

static uint8_t keep_filter[RADIO_MODES], keep_agc[RADIO_MODES];  /* as radio.c's tables, + 1 */
static int sent_filter, sent_agc, sent_funcs;                    /* words "sent" */

/* stock's filters: SSB five (two wide ones need our DSP: not ok here), CW
 * RTTY AM FM three, WFM none, DV one */
int radio_filter_count(int mode)
{
    if (mode == RADIO_LSB || mode == RADIO_USB)
        return 5;
    if (mode == RADIO_WFM)
        return 0;
    if (RADIO_MODE_DV(mode))
        return 1;
    return 3;
}

int radio_filter_ok(int mode, int f)
{
    if (f < 0 || f >= radio_filter_count(mode))
        return 0;
    return radio_filter_count(mode) - f <= 3;   /* the wide SSB ones: not with stock's DSP */
}

int radio_func_ok(int func, int mode)
{
    if (func == RADIO_FUNC_AGC)
        return mode != RADIO_FM && mode != RADIO_WFM && !RADIO_MODE_DV(mode);
    return 1;
}

void radio_mode_keep(int mode, int filter, int agc)
{
    if (mode < 0 || mode >= RADIO_MODES)
        return;
    if (filter >= 0 && radio_filter_ok(mode, filter))
        keep_filter[mode] = (uint8_t)(filter + 1);
    if (agc >= RADIO_AGC_FAST && agc <= RADIO_AGC_SLOW && radio_func_ok(RADIO_FUNC_AGC, mode))
        keep_agc[mode] = (uint8_t)(agc + 1);
}

void radio_filter(int f)
{
    if (!radio.rx || !radio_filter_ok(radio.mode, f))
        return;
    keep_filter[radio.mode] = (uint8_t)(f + 1);
    radio.filter = f;
    sent_filter++;
}

void radio_agc(int a)
{
    if (!radio.rx || a < 0 || a > 2 || !radio_func_ok(RADIO_FUNC_AGC, radio.mode))
        return;
    keep_agc[radio.mode] = (uint8_t)(a + 1);
    radio.agc = a;
    sent_agc++;
}

void radio_funcs(int nb, int nr, int notch)
{
    if (nb >= 0)
        radio.nb = nb;
    if (nr >= 0)
        radio.nr = nr;
    if (notch >= 0)
        radio.notch = notch;
    sent_funcs++;
}

int radio_mode_filter(int mode)
{
    int n = radio_filter_count(mode);

    if (!n)
        return -1;
    if (keep_filter[mode] && radio_filter_ok(mode, keep_filter[mode] - 1))
        return keep_filter[mode] - 1;
    return mode == RADIO_FM || n < 2 ? 0 : n - 2;
}

/* radio.c's radio_set, as far as this needs: the mode's kept filter / AGC */
static void radio_go(uint32_t hz, int mode)
{
    radio.hz = hz;
    radio.mode = mode;
    radio.rx = 1;
    radio.filter = radio_mode_filter(mode);
    radio.agc = !radio_func_ok(RADIO_FUNC_AGC, mode) ? RADIO_AGC_FAST
              : keep_agc[mode] ? keep_agc[mode] - 1 : RADIO_AGC_MID;
}

/* ------------------------------------------------- the settings in RAM */

static struct settings set;
static int sets;                        /* settings_set calls that changed something */

void settings_get(struct settings *s)
{
    *s = set;
}

static void (*other)(void);             /* another task's save, just before this one's */

static int set_held;                    /* a settings copy loaded: no change taken until the restart */

static void other_saves(void)
{
    void (*f)(void) = other;

    other = 0;
    if (f)
        f();
}

void settings_set(const struct settings *s)
{
    other_saves();
    if (set_held)
        return;
    if (memcmp(&set, s, sizeof set))
        sets++;
    set = *s;
}

static void (*before_update)(void);     /* the GUI task's turn, before the one step */
void settings_update(int (*fn)(struct settings *s, void *arg), void *arg)
{
    if (before_update) {
        void (*f)(void) = before_update;

        before_update = 0;
        f();
    }
    struct settings s;

    other_saves();
    s = set;
    if (!set_held && fn(&s, arg)) {
        if (memcmp(&set, &s, sizeof set))
            sets++;
        set = s;
    }
}

/* a power cycle: the radio's tables gone, the settings as saved */
static void power_cycle(void)
{
    memset(&radio, 0, sizeof radio);
    memset(keep_filter, 0, sizeof keep_filter);
    memset(keep_agc, 0, sizeof keep_agc);
    radio_want_filter = radio_want_agc = radio_want_nb = radio_want_nr = radio_want_notch = -1;
    radio_wfm_mono = 0;
    radio_ssb_tbw = PASSBAND_TBW_MID;
    radio_want_passband = 0;
    voice_set_req = -1;
    sent_filter = sent_agc = sent_funcs = 0;
}

/* main.c's start: kept, radio_set, the functions */
static void start(uint32_t hz, int mode)
{
    struct settings s;

    power_cycle();
    settings_get(&s);
    voice_radio_keep(&s);
    radio_go(hz, mode);
    voice_radio_funcs(&s);
}

/* the bytes outside 616..634 (450..468 on cloud/settings-voice),
 * 760..761 (the second pass) and 864 on (the SHARC's receive options) equal:
 * nothing else changed */
static int others_same(const struct settings *a, const struct settings *b)
{
    const uint8_t *x = (const uint8_t *)a, *y = (const uint8_t *)b;
    size_t lo = offsetof(struct settings, vs_agc), hi = offsetof(struct settings, pad635);
    size_t lo2 = offsetof(struct settings, vs_wfm_mono), hi2 = offsetof(struct settings, pad762);
    size_t lo3 = offsetof(struct settings, vs_wfm_deemph), hi3 = sizeof(struct settings);

    for (size_t i = 0; i < sizeof *a; i++)
        if ((i < lo || i >= hi) && (i < lo2 || i >= hi2) && (i < lo3 || i >= hi3) && x[i] != y[i])
            return 0;
    return 1;
}

/* ------------------------------------------------------------ the tests */

static void test_old_files(void)
{
    struct settings s;

    memset(&s, 0, sizeof s);            /* a file before them: every byte 0 */
    for (int m = -1; m <= RADIO_MODES; m++) {
        CHECK_EQ(voice_set_filter(&s, m), -1);
        CHECK_EQ(voice_set_agc(&s, m), -1);
    }
    CHECK_EQ(voice_set_start_funcs(&s), 0);
    CHECK_EQ(voice_set_dpmr_chan(&s), 0);

    /* damaged bytes read as "none kept", never past the tables */
    memset(s.vs_agc, 0xFF, sizeof s.vs_agc);
    memset(s.vs_filter, 0xFF, sizeof s.vs_filter);
    s.vs_funcs = 0xF8;                  /* only unknown bits */
    s.vs_funcs_start = 0xFF;
    s.dpmr_chan = 17;
    for (int m = 0; m < RADIO_MODES; m++) {
        CHECK_EQ(voice_set_filter(&s, m), -1);
        CHECK_EQ(voice_set_agc(&s, m), -1);
    }
    CHECK_EQ(voice_set_start_funcs(&s), 0);
    CHECK_EQ(voice_set_dpmr_chan(&s), 0);
    s.vs_agc[0] = 4;                    /* one past SLOW */
    CHECK_EQ(voice_set_agc(&s, RADIO_LSB), -1);
    s.vs_filter[0] = VOICE_FILTERS_MAX + 1;
    CHECK_EQ(voice_set_filter(&s, RADIO_LSB), -1);
}

/* a start with nothing saved: every mode its default, as before */
static void test_defaults_start(void)
{
    memset(&set, 0, sizeof set);
    start(14200000, RADIO_USB);
    CHECK_EQ(radio.filter, 3);          /* n - 2, stock's FIL2 */
    CHECK_EQ(radio.agc, RADIO_AGC_MID);
    CHECK_EQ(radio.nb | radio.nr | radio.notch, 0);
    for (int m = 0; m < RADIO_MODES; m++)
        CHECK_EQ(keep_filter[m] | keep_agc[m], 0);
}

/* left on the main screen, kept, and back after a power cycle */
static void test_kept_across_start(void)
{
    struct settings before;

    memset(&set, 0, sizeof set);
    start(14200000, RADIO_USB);
    radio_filter(4);                    /* the narrowest */
    radio_agc(RADIO_AGC_SLOW);
    radio_funcs(1, 1, 0);
    voice_radio_poll();
    CHECK_EQ(set.vs_filter[RADIO_USB], 5);
    CHECK_EQ(set.vs_agc[RADIO_USB], RADIO_AGC_SLOW + 1);
    CHECK_EQ(set.vs_funcs, VOICE_FUNC_NB | VOICE_FUNC_NR);
    /* AM too */
    radio_go(1000000, RADIO_AM);
    radio_filter(0);
    radio_agc(RADIO_AGC_FAST);
    voice_radio_poll();
    CHECK_EQ(set.vs_filter[RADIO_AM], 1);
    CHECK_EQ(set.vs_agc[RADIO_AM], RADIO_AGC_FAST + 1);
    /* FM: its filter, no AGC (fixed FAST) */
    radio_go(146520000, RADIO_FM);
    radio_filter(2);
    voice_radio_poll();
    CHECK_EQ(set.vs_filter[RADIO_FM], 3);
    CHECK_EQ(set.vs_agc[RADIO_AM], RADIO_AGC_FAST + 1);   /* unchanged */
    /* WFM: no filter, nothing kept for it */
    before = set;
    radio_go(102100000, RADIO_WFM);
    voice_radio_poll();
    CHECK_EQ(set.vs_filter[RADIO_WFM], 0);
    CHECK(!memcmp(&before, &set, sizeof set));

    /* the power cycle: on USB, each mode as left */
    start(14200000, RADIO_USB);
    CHECK_EQ(radio.filter, 4);
    CHECK_EQ(radio.agc, RADIO_AGC_SLOW);
    CHECK_EQ(radio.nb, 1);
    CHECK_EQ(radio.nr, 1);
    CHECK_EQ(radio.notch, 0);
    radio_go(1000000, RADIO_AM);
    CHECK_EQ(radio.filter, 0);
    CHECK_EQ(radio.agc, RADIO_AGC_FAST);
    radio_go(146520000, RADIO_FM);
    CHECK_EQ(radio.filter, 2);
    CHECK_EQ(radio.agc, RADIO_AGC_FAST);
    /* LSB was never touched: its default */
    radio_go(7100000, RADIO_LSB);
    CHECK_EQ(radio.filter, 3);
    CHECK_EQ(radio.agc, RADIO_AGC_MID);
}

/* SET > Voice Modes > NB/NR/Notch at start: OFF */
static void test_funcs_off_at_start(void)
{
    memset(&set, 0, sizeof set);
    set.vs_funcs = VOICE_FUNC_ALL;
    start(14200000, RADIO_USB);
    CHECK_EQ(radio.nb & radio.nr & radio.notch, 1);
    voice_set_req = VOICE_REQ(VOICE_REQ_START, 0, VOICE_START_OFF);
    voice_radio_poll();
    CHECK_EQ(set.vs_funcs_start, VOICE_START_OFF);
    CHECK_EQ(radio.nb & radio.nr & radio.notch, 1);   /* now: as they are */
    start(14200000, RADIO_USB);
    CHECK_EQ(radio.nb | radio.nr | radio.notch, 0);
    voice_set_req = VOICE_REQ(VOICE_REQ_START, 0, 0);
    voice_radio_poll();
    CHECK_EQ(set.vs_funcs_start, 0);
}

/* the page's requests: the mode the radio is in at once, another kept
 * for when it goes there; a filter its DSP cannot take is not kept */
static void test_requests(void)
{
    memset(&set, 0, sizeof set);
    start(14200000, RADIO_USB);
    voice_set_req = VOICE_REQ(VOICE_REQ_AGC, RADIO_USB, RADIO_AGC_FAST);
    voice_radio_poll();
    CHECK_EQ(voice_set_req, -1);
    CHECK_EQ(radio.agc, RADIO_AGC_FAST);
    CHECK_EQ(sent_agc, 1);
    CHECK_EQ(set.vs_agc[RADIO_USB], RADIO_AGC_FAST + 1);

    voice_set_req = VOICE_REQ(VOICE_REQ_FILTER, RADIO_AM, 2);
    voice_radio_poll();
    CHECK_EQ(sent_filter, 0);           /* not the mode it is in: no word */
    CHECK_EQ(radio.filter, 3);
    CHECK_EQ(keep_filter[RADIO_AM], 3);
    CHECK_EQ(set.vs_filter[RADIO_AM], 3);
    radio_go(1000000, RADIO_AM);
    CHECK_EQ(radio.filter, 2);

    /* a wide SSB filter with stock's DSP: refused, the radio stays where
     * it can be, and the tracking puts what it is on back in the settings */
    radio_go(14200000, RADIO_USB);
    voice_set_req = VOICE_REQ(VOICE_REQ_FILTER, RADIO_USB, 0);
    voice_radio_poll();
    CHECK_EQ(radio.filter, 3);
    CHECK_EQ(set.vs_filter[RADIO_USB], 4);

    /* not requests: nothing changes */
    {
        static const int bad[] = { VOICE_REQ(0, 0, 0), VOICE_REQ(9, 0, 0), VOICE_REQ(VOICE_REQ_AGC, 6, 0),
                                   VOICE_REQ(VOICE_REQ_AGC, 0, 3), VOICE_REQ(VOICE_REQ_FILTER, 8, 0),
                                   VOICE_REQ(VOICE_REQ_FILTER, 0, VOICE_FILTERS_MAX) };
        struct settings s = set, was = set;
        int m;

        for (int i = 0; i < (int)(sizeof bad / sizeof bad[0]); i++) {
            CHECK_EQ(voice_set_take(&s, bad[i], &m), 0);
            CHECK_EQ(m, -1);
            CHECK(!memcmp(&s, &was, sizeof s));
        }
        CHECK_EQ(voice_set_take(&s, -1, &m), 0);
    }
}

/* a code plug pick's channel and another page's byte, saved by another task
 * between this poll's look at the settings and its save: both stay */
static void pick_saved(void)
{
    set.cp_ch = 300;
    set.split_hz = 14205000;
}

static void test_other_saves_stay(void)
{
    memset(&set, 0, sizeof set);
    start(14200000, RADIO_USB);
    radio_filter(4);
    other = pick_saved;
    voice_radio_poll();                 /* the filter tracked */
    CHECK(!other);
    CHECK_EQ(set.vs_filter[RADIO_USB], 5);
    CHECK_EQ(set.cp_ch, 300);
    CHECK_EQ(set.split_hz, 14205000);
    set.cp_ch = 0;
    set.split_hz = 0;
    other = pick_saved;
    voice_set_req = VOICE_REQ(VOICE_REQ_AGC, RADIO_USB, RADIO_AGC_FAST);
    voice_radio_poll();                 /* the page's request */
    CHECK(!other);
    CHECK_EQ(set.vs_agc[RADIO_USB], RADIO_AGC_FAST + 1);
    CHECK_EQ(set.cp_ch, 300);
    CHECK_EQ(set.split_hz, 14205000);
}

/* the settings held (a settings copy loaded): the page's request is in
 * force at once all the same, only not saved */
static void test_held_still_live(void)
{
    memset(&set, 0, sizeof set);
    start(14200000, RADIO_USB);
    set_held = 1;
    voice_set_req = VOICE_REQ(VOICE_REQ_AGC, RADIO_USB, RADIO_AGC_FAST);
    voice_radio_poll();
    CHECK_EQ(voice_set_req, -1);
    CHECK_EQ(radio.agc, RADIO_AGC_FAST);
    CHECK_EQ(sent_agc, 1);
    CHECK_EQ(set.vs_agc[RADIO_USB], 0);
    set_held = 0;
}

/* a change waiting for radio_poll is not tracked over */
static void test_waiting_not_tracked(void)
{
    memset(&set, 0, sizeof set);
    start(14200000, RADIO_USB);
    voice_radio_poll();
    CHECK_EQ(set.vs_filter[RADIO_USB], 4);
    radio_want_filter = 2;              /* the screen asked; the radio is still on 3 */
    radio.filter = 1;                   /* (an odd value, to see it is not taken) */
    voice_radio_poll();
    CHECK_EQ(set.vs_filter[RADIO_USB], 4);
    radio_want_filter = -1;
    radio_filter_before = 2;            /* the same, a request asked after it */
    voice_radio_poll();
    CHECK_EQ(set.vs_filter[RADIO_USB], 4);
    radio_filter_before = -1;
    radio_want_nb = 1;
    radio.filter = 3;
    radio.nb = 0;
    set.vs_funcs = VOICE_FUNC_NB;
    voice_radio_poll();
    CHECK_EQ(set.vs_funcs, VOICE_FUNC_NB);
    radio_want_nb = -1;
    voice_radio_poll();
    CHECK_EQ(set.vs_funcs, 0);
    /* before the receiver is up: nothing tracked */
    power_cycle();
    memset(&set, 0, sizeof set);
    {
        int was = sets;

        voice_radio_poll();
        CHECK_EQ(sets, was);
    }
    CHECK_EQ(set.vs_funcs | set.vs_filter[0] | set.vs_agc[0], 0);
}

static int ok_odd(int mode, int f)
{
    (void)mode;
    return f & 1;
}

static int ok_none(int mode, int f)
{
    (void)mode;
    (void)f;
    return 0;
}

static void test_steps(void)
{
    CHECK_EQ(voice_set_next_agc(RADIO_AGC_FAST), RADIO_AGC_MID);
    CHECK_EQ(voice_set_next_agc(RADIO_AGC_MID), RADIO_AGC_SLOW);
    CHECK_EQ(voice_set_next_agc(RADIO_AGC_SLOW), RADIO_AGC_FAST);
    CHECK_EQ(voice_set_next_agc(-1), RADIO_AGC_FAST);
    CHECK_EQ(voice_set_next_agc(9), RADIO_AGC_FAST);

    CHECK_EQ(voice_set_next_filter(RADIO_USB, 2, 5, radio_filter_ok), 3);
    CHECK_EQ(voice_set_next_filter(RADIO_USB, 4, 5, radio_filter_ok), 2);  /* past the wide two */
    CHECK_EQ(voice_set_next_filter(RADIO_AM, 2, 3, radio_filter_ok), 0);
    CHECK_EQ(voice_set_next_filter(RADIO_AM, -1, 3, radio_filter_ok), 0);
    CHECK_EQ(voice_set_next_filter(RADIO_AM, 7, 3, radio_filter_ok), 0);
    CHECK_EQ(voice_set_next_filter(RADIO_AM, 1, 4, ok_odd), 3);
    CHECK_EQ(voice_set_next_filter(RADIO_AM, 3, 4, ok_odd), 1);
    CHECK_EQ(voice_set_next_filter(RADIO_AM, 0, 3, ok_none), -1);
    CHECK_EQ(voice_set_next_filter(RADIO_WFM, -1, 0, radio_filter_ok), -1);
    CHECK_EQ(voice_set_next_filter(RADIO_DV, 0, 1, radio_filter_ok), 0);  /* the one only */
}

static void test_dpmr(void)
{
    struct settings s;

    memset(&s, 0, sizeof s);
    voice_set_dpmr(&s, 0, 1, 7);
    CHECK_EQ(s.dpmr_voice_off, 1);
    CHECK_EQ(s.dpmr_invert, 1);
    CHECK_EQ(voice_set_dpmr_chan(&s), 7);
    voice_set_dpmr(&s, 1, 0, 0);        /* the frequency found: not kept */
    CHECK_EQ(s.dpmr_voice_off | s.dpmr_invert | s.dpmr_chan, 0);
    voice_set_dpmr(&s, 5, 9, 17);       /* any true, a channel past the 16 */
    CHECK_EQ(s.dpmr_voice_off, 0);
    CHECK_EQ(s.dpmr_invert, 1);
    CHECK_EQ(s.dpmr_chan, 0);
    voice_set_dpmr(&s, 1, 0, 16);
    CHECK_EQ(voice_set_dpmr_chan(&s), 16);
}

/* thousands of random states and requests on a settings block of random
 * bytes: only the voice bytes ever change, so Transmit, Max TX Power, Web
 * PTT and everything else stay as they were */
static void test_nothing_else(void)
{
    srand(705);
    for (int round = 0; round < 20000; round++) {
        struct settings s, was;
        struct voice_now n;
        int m;

        for (size_t i = 0; i < sizeof s; i++)
            ((uint8_t *)&s)[i] = (uint8_t)rand();
        if (round & 1)
            s.tx_enable = 0;            /* OFF, as shipped */
        was = s;
        n.mode = rand() % (RADIO_MODES + 4) - 2;
        n.filter = rand() % 12 - 2;
        n.agc = rand() % 6 - 2;
        n.agc_ok = rand() & 1;
        n.nb = rand() & 1;
        n.nr = rand() & 1;
        n.notch = rand() % 3;
        voice_set_track(&s, &n);
        voice_set_take(&s, rand() % 0x50000 - 0x100, &m);
        voice_set_dpmr(&s, rand() & 1, rand() & 1, rand() % 20 - 2);
        CHECK(others_same(&s, &was));
        CHECK_EQ(s.tx_enable, was.tx_enable);
        CHECK_EQ(s.tx_max_pct, was.tx_max_pct);
        CHECK_EQ(s.web_ptt, was.web_ptt);
        if (round & 1)
            CHECK_EQ(s.tx_enable, 0);
        /* and every value read back is one the radio can be given */
        for (int k = 0; k < RADIO_MODES; k++) {
            int f = voice_set_filter(&s, k), a = voice_set_agc(&s, k);

            CHECK(f >= -1 && f < VOICE_FILTERS_MAX);
            CHECK(a >= -1 && a <= RADIO_AGC_SLOW);
        }
        CHECK((voice_set_start_funcs(&s) & ~VOICE_FUNC_ALL) == 0);
    }
}

/* WFM stereo / mono and SSB's TBW (the second pass, bytes 760..761):
 * old files read the defaults, damaged bytes too; the page's requests are
 * kept, reach the radio's variables at once and after a power cycle; and
 * TBW asks for SSB's words again, WFM's mono does not need to */
static void test_wfm_tbw(void)
{
    struct settings s;
    int m;

    memset(&s, 0, sizeof s);            /* every file before them */
    CHECK_EQ(voice_set_wfm_mono(&s), 0);
    CHECK_EQ(voice_set_tbw(&s), PASSBAND_TBW_MID);
    for (int v = 0; v < 256; v++) {     /* any byte: one of the three, mono only on exactly 1 */
        s.vs_wfm_mono = (uint8_t)v;
        s.vs_ssb_tbw = (uint8_t)v;
        CHECK_EQ(voice_set_wfm_mono(&s), v == VOICE_WFM_MONO);
        CHECK_EQ(voice_set_tbw(&s), v >= 1 && v <= 5 ? v - 1 : PASSBAND_TBW_MID);
    }
    CHECK_EQ(voice_set_next_tbw(PASSBAND_TBW_WIDE), PASSBAND_TBW_MID);
    CHECK_EQ(voice_set_next_tbw(PASSBAND_TBW_MID), PASSBAND_TBW_NAR);
    CHECK_EQ(voice_set_next_tbw(PASSBAND_TBW_NAR), PASSBAND_TBW_4K);    /* offered since TX EQ's bench */
    CHECK_EQ(voice_set_next_tbw(PASSBAND_TBW_4K), PASSBAND_TBW_5K);
    CHECK_EQ(voice_set_next_tbw(PASSBAND_TBW_5K), PASSBAND_TBW_WIDE);
    CHECK_EQ(voice_set_next_tbw(7), PASSBAND_TBW_NAR);
    /* a request out of range changes nothing */
    memset(&s, 0, sizeof s);
    CHECK_EQ(voice_set_take(&s, VOICE_REQ(VOICE_REQ_TBW, 0, PASSBAND_TBW_5K + 1), &m), 0);
    CHECK_EQ(s.vs_ssb_tbw, 0);
    CHECK_EQ(voice_set_take(&s, VOICE_REQ(VOICE_REQ_WFM_MONO, 0, 5), &m), 1);
    CHECK_EQ(s.vs_wfm_mono, 0);         /* anything but MONO: stereo */
    CHECK_EQ(m, -1);

    /* a start with nothing saved: stereo, MID, as before */
    memset(&set, 0, sizeof set);
    start(14200000, RADIO_USB);
    CHECK_EQ(radio_wfm_mono, 0);
    CHECK_EQ(radio_ssb_tbw, PASSBAND_TBW_MID);
    /* the page: MONO, then NAR */
    voice_set_req = VOICE_REQ(VOICE_REQ_WFM_MONO, 0, VOICE_WFM_MONO);
    voice_radio_poll();
    CHECK_EQ(set.vs_wfm_mono, VOICE_WFM_MONO);
    CHECK_EQ(radio_wfm_mono, 1);
    CHECK_EQ(radio_want_passband, 0);   /* the 66 word goes on its own poll */
    voice_set_req = VOICE_REQ(VOICE_REQ_TBW, 0, PASSBAND_TBW_NAR);
    voice_radio_poll();
    CHECK_EQ(set.vs_ssb_tbw, PASSBAND_TBW_NAR + 1);
    CHECK_EQ(radio_ssb_tbw, PASSBAND_TBW_NAR);
    CHECK_EQ(radio_want_passband, 1);   /* SSB's 22 word again, with the new byte */
    /* the same again: nothing to resend */
    radio_want_passband = 0;
    voice_set_req = VOICE_REQ(VOICE_REQ_TBW, 0, PASSBAND_TBW_NAR);
    voice_radio_poll();
    CHECK_EQ(radio_want_passband, 0);
    /* a power cycle: as left */
    start(102100000, RADIO_WFM);
    CHECK_EQ(radio_wfm_mono, 1);
    CHECK_EQ(radio_ssb_tbw, PASSBAND_TBW_NAR);
    /* and back */
    voice_set_req = VOICE_REQ(VOICE_REQ_WFM_MONO, 0, 0);
    voice_radio_poll();
    voice_set_req = VOICE_REQ(VOICE_REQ_TBW, 0, PASSBAND_TBW_WIDE);
    voice_radio_poll();
    start(14200000, RADIO_USB);
    CHECK_EQ(radio_wfm_mono, 0);
    CHECK_EQ(radio_ssb_tbw, PASSBAND_TBW_WIDE);
    /* neither touched Transmit, the power cap or anything else */
    CHECK_EQ(set.tx_enable, 0);
    CHECK_EQ(set.tx_max_pct, 0);
}

/* WFM's de-emphasis (byte 864, the SHARC's receive options): old files
 * and damaged bytes read AUTO; AUTO is 75 us on the US plan (and while
 * the region is not known yet), 50 us on every other; the page's choice
 * is kept and wins over the region; the word the radio task sends follows
 * (drivers/rx_dsp.c), once a change and again on a resend */
static void test_deemph(void)
{
    struct settings s;
    struct rx_dsp want = { -1, 0 }, sent = { -1, 0 };
    uint32_t w[RX_DSP_MAX_WORDS];
    int m;

    memset(&s, 0, sizeof s);            /* every file before it */
    CHECK_EQ(voice_set_deemph(&s), VOICE_DEEMPH_AUTO);
    for (int v = 0; v < 256; v++) {
        s.vs_wfm_deemph = (uint8_t)v;
        CHECK_EQ(voice_set_deemph(&s), v == 1 || v == 2 ? v : VOICE_DEEMPH_AUTO);
        CHECK_EQ(voice_set_deemph50(&s, 1), v == 2);
        CHECK_EQ(voice_set_deemph50(&s, 0), v != 1);
    }
    CHECK_EQ(voice_set_next_deemph(VOICE_DEEMPH_AUTO), VOICE_DEEMPH_75);
    CHECK_EQ(voice_set_next_deemph(VOICE_DEEMPH_75), VOICE_DEEMPH_50);
    CHECK_EQ(voice_set_next_deemph(VOICE_DEEMPH_50), VOICE_DEEMPH_AUTO);
    memset(&s, 0, sizeof s);
    CHECK_EQ(voice_set_take(&s, VOICE_REQ(VOICE_REQ_DEEMPH, 0, 3), &m), 0);
    CHECK_EQ(s.vs_wfm_deemph, 0);
    CHECK_EQ(voice_set_take(&s, VOICE_REQ(VOICE_REQ_DEEMPH, 0, VOICE_DEEMPH_50), &m), 1);
    CHECK_EQ(s.vs_wfm_deemph, VOICE_DEEMPH_50);
    CHECK_EQ(m, -1);

    /* the radio task's variable: AUTO by the region */
    memset(&set, 0, sizeof set);
    region.state = 0;                   /* not known yet: 75 us, as the DSP starts */
    region_us = 0;
    start(102100000, RADIO_WFM);
    CHECK_EQ(rx_dsp_deemph50, 0);
    region.state = 1;                   /* decided: not the US plan */
    voice_radio_poll();
    CHECK_EQ(rx_dsp_deemph50, 1);
    region_us = 1;                      /* the US plan */
    voice_radio_poll();
    CHECK_EQ(rx_dsp_deemph50, 0);
    /* the page's 50 us wins over the US plan, kept over a power cycle */
    voice_set_req = VOICE_REQ(VOICE_REQ_DEEMPH, 0, VOICE_DEEMPH_50);
    voice_radio_poll();
    voice_radio_poll();
    CHECK_EQ(set.vs_wfm_deemph, VOICE_DEEMPH_50);
    CHECK_EQ(rx_dsp_deemph50, 1);
    start(102100000, RADIO_WFM);
    CHECK_EQ(rx_dsp_deemph50, 1);
    CHECK_EQ(set.tx_enable, 0);

    /* the words: none while not known, one on a change, none again, all on a resend */
    want.deemph50 = -1;
    CHECK_EQ(rx_dsp_words(&want, &sent, 1, w), 0);
    want.deemph50 = 1;
    CHECK_EQ(rx_dsp_words(&want, &sent, 0, w), 1);
    CHECK_EQ(w[0], 0x5D010001u);
    CHECK_EQ(rx_dsp_words(&want, &sent, 0, w), 0);
    CHECK_EQ(rx_dsp_words(&want, &sent, 1, w), 1);
    CHECK_EQ(w[0], 0x5D010001u);
    want.deemph50 = 0;
    CHECK_EQ(rx_dsp_words(&want, &sent, 0, w), 1);
    CHECK_EQ(w[0], 0x5D010000u);
    CHECK_EQ(w[0] >> 24, RX_DSP_WORD);  /* only ever the receive options' word */
}

/* The noise blanker's LEVEL, WIDTH and DEPTH (bytes 865..867): old files
 * and bytes out of range read stock's defaults, which make stock's word
 * 24077F80; the word matches stock's bytes as DSP.md has them; the page's
 * steps; the requests kept and refused; the radio task's word follows,
 * sent once on a change and again on a resend, beside the de-emphasis */
static void test_nb(void)
{
    static const struct { int lvl; uint32_t ll; } lv[] = {
        { 50, 0x80 }, { 51, 0x83 }, { 52, 0x85 }, { 53, 0x88 },
    };
    static const struct { int wid; uint32_t ww; } wd[] = {
        { 48, 0x7A }, { 49, 0x7C }, { 50, 0x7F }, { 52, 0x84 },
    };
    struct settings s;
    struct rx_dsp want = { -1, 0 }, sent = { -1, 0 };
    uint32_t w[RX_DSP_MAX_WORDS];
    int m;

    memset(&s, 0, sizeof s);            /* every file before them */
    CHECK_EQ(voice_set_nb_level(&s), 50);
    CHECK_EQ(voice_set_nb_width(&s), 50);
    CHECK_EQ(voice_set_nb_depth(&s), 8);
    CHECK_EQ(rx_dsp_nb_word(voice_set_nb_level(&s), voice_set_nb_width(&s), voice_set_nb_depth(&s)), 0x24077F80u);
    for (int v = 0; v < 256; v++) {     /* any byte: in range, else the default */
        s.vs_nb_level = s.vs_nb_width = s.vs_nb_depth = (uint8_t)v;
        CHECK_EQ(voice_set_nb_level(&s), v >= 1 && v <= 101 ? v - 1 : 50);
        CHECK_EQ(voice_set_nb_width(&s), v >= 1 && v <= 101 ? v - 1 : 50);
        CHECK_EQ(voice_set_nb_depth(&s), v >= 1 && v <= 10 ? v : 8);
    }
    /* stock's bytes (DSP.md): LEVEL 50..53 % exactly, WIDTH where read */
    for (unsigned i = 0; i < sizeof lv / sizeof lv[0]; i++)
        CHECK_EQ(rx_dsp_nb_word(lv[i].lvl, 50, 8) & 0xFF, lv[i].ll);
    for (unsigned i = 0; i < sizeof wd / sizeof wd[0]; i++)
        CHECK_EQ(rx_dsp_nb_word(50, wd[i].wid, 8) >> 8 & 0xFF, wd[i].ww);
    CHECK_EQ(rx_dsp_nb_word(50, 50, 9) >> 16 & 0xFF, 0x08u);    /* DEPTH 9: 08 */
    CHECK_EQ(rx_dsp_nb_word(50, 50, 10) >> 16 & 0xFF, 0x09u);
    CHECK_EQ(rx_dsp_nb_word(-5, 300, 0), 0x2400FF00u);          /* held to the ranges */
    CHECK_EQ(rx_dsp_nb_word(100, 0, 11), 0x240900FFu);
    /* the page's steps */
    CHECK_EQ(voice_set_next_nb_pct(50), 60);
    CHECK_EQ(voice_set_next_nb_pct(95), 100);
    CHECK_EQ(voice_set_next_nb_pct(100), 0);
    CHECK_EQ(voice_set_next_nb_pct(0), 10);
    CHECK_EQ(voice_set_next_nb_depth(8), 9);
    CHECK_EQ(voice_set_next_nb_depth(10), 1);
    /* requests: in range kept (+ 1 for LEVEL and WIDTH), else refused */
    memset(&s, 0, sizeof s);
    CHECK_EQ(voice_set_take(&s, VOICE_REQ(VOICE_REQ_NB_LEVEL, 0, 101), &m), 0);
    CHECK_EQ(voice_set_take(&s, VOICE_REQ(VOICE_REQ_NB_WIDTH, 0, 101), &m), 0);
    CHECK_EQ(voice_set_take(&s, VOICE_REQ(VOICE_REQ_NB_DEPTH, 0, 0), &m), 0);
    CHECK_EQ(voice_set_take(&s, VOICE_REQ(VOICE_REQ_NB_DEPTH, 0, 11), &m), 0);
    CHECK_EQ(s.vs_nb_level | s.vs_nb_width | s.vs_nb_depth, 0);
    CHECK_EQ(voice_set_take(&s, VOICE_REQ(VOICE_REQ_NB_LEVEL, 0, 0), &m), 1);
    CHECK_EQ(voice_set_nb_level(&s), 0);
    CHECK_EQ(voice_set_take(&s, VOICE_REQ(VOICE_REQ_NB_WIDTH, 0, 100), &m), 1);
    CHECK_EQ(voice_set_nb_width(&s), 100);
    CHECK_EQ(voice_set_take(&s, VOICE_REQ(VOICE_REQ_NB_DEPTH, 0, 1), &m), 1);
    CHECK_EQ(voice_set_nb_depth(&s), 1);
    CHECK_EQ(m, -1);

    /* the radio task's word: the default at start, the page's after */
    memset(&set, 0, sizeof set);
    start(14200000, RADIO_USB);
    CHECK_EQ(rx_dsp_nb, 0x24077F80u);
    voice_set_req = VOICE_REQ(VOICE_REQ_NB_DEPTH, 0, 10);
    voice_radio_poll();
    voice_radio_poll();
    CHECK_EQ(set.vs_nb_depth, 10);
    CHECK_EQ(rx_dsp_nb, 0x24097F80u);
    start(14200000, RADIO_USB);         /* kept over a power cycle */
    CHECK_EQ(rx_dsp_nb, 0x24097F80u);
    CHECK_EQ(radio.nb, 0);              /* NB on or off is not these bytes' */
    CHECK_EQ(set.tx_enable, 0);

    /* the words: both options, once; again on a resend */
    want.deemph50 = 0;
    want.nb = 0x24077F80u;
    CHECK_EQ(rx_dsp_words(&want, &sent, 0, w), 2);
    CHECK_EQ(w[0], 0x5D010000u);
    CHECK_EQ(w[1], 0x24077F80u);
    CHECK_EQ(rx_dsp_words(&want, &sent, 0, w), 0);
    want.nb = 0x24087F80u;
    CHECK_EQ(rx_dsp_words(&want, &sent, 0, w), 1);
    CHECK_EQ(w[0], 0x24087F80u);
    CHECK_EQ(rx_dsp_words(&want, &sent, 1, w), 2);
    for (int i = 0; i < 2; i++)         /* only ever these two words */
        CHECK(w[i] >> 24 == RX_DSP_WORD || w[i] >> 24 == RX_DSP_NB_WORD);
}

/* NR's level (byte 868): old files and bytes out of range read stock's
 * 4; the word is stock's 46 00 00 LL; the page's step; requests kept and
 * refused; the radio task's word follows and is sent beside the others */
static void test_nr_level(void)
{
    struct settings s;
    struct rx_dsp want = { -1, 0, 0 }, sent = { -1, 0, 0 };
    uint32_t w[RX_DSP_MAX_WORDS];
    int m;

    memset(&s, 0, sizeof s);
    CHECK_EQ(voice_set_nr_level(&s), 4);
    CHECK_EQ(rx_dsp_nr_word(voice_set_nr_level(&s)), 0x46000004u);  /* stock's own */
    for (int v = 0; v < 256; v++) {
        s.vs_nr_level = (uint8_t)v;
        CHECK_EQ(voice_set_nr_level(&s), v >= 1 && v <= 16 ? v - 1 : 4);
    }
    CHECK_EQ(rx_dsp_nr_word(0), 0x46000000u);
    CHECK_EQ(rx_dsp_nr_word(15), 0x4600000Fu);
    CHECK_EQ(rx_dsp_nr_word(16), 0x4600000Fu);  /* held to 0..15 */
    CHECK_EQ(rx_dsp_nr_word(-1), 0x46000000u);
    CHECK_EQ(voice_set_next_nr_level(4), 5);
    CHECK_EQ(voice_set_next_nr_level(15), 0);
    memset(&s, 0, sizeof s);
    CHECK_EQ(voice_set_take(&s, VOICE_REQ(VOICE_REQ_NR_LEVEL, 0, 16), &m), 0);
    CHECK_EQ(s.vs_nr_level, 0);
    CHECK_EQ(voice_set_take(&s, VOICE_REQ(VOICE_REQ_NR_LEVEL, 0, 0), &m), 1);
    CHECK_EQ(voice_set_nr_level(&s), 0);
    CHECK_EQ(voice_set_take(&s, VOICE_REQ(VOICE_REQ_NR_LEVEL, 0, 15), &m), 1);
    CHECK_EQ(voice_set_nr_level(&s), 15);

    memset(&set, 0, sizeof set);
    start(7074000, RADIO_LSB);
    CHECK_EQ(rx_dsp_nr, 0x46000004u);
    voice_set_req = VOICE_REQ(VOICE_REQ_NR_LEVEL, 0, 9);
    voice_radio_poll();
    voice_radio_poll();
    CHECK_EQ(set.vs_nr_level, 10);
    CHECK_EQ(rx_dsp_nr, 0x46000009u);
    start(7074000, RADIO_LSB);          /* kept over a power cycle */
    CHECK_EQ(rx_dsp_nr, 0x46000009u);
    CHECK_EQ(radio.nr, 0);              /* NR on or off is not this byte's */
    CHECK_EQ(set.tx_enable, 0);

    want.deemph50 = 1;
    want.nb = 0x24077F80u;
    want.nr = 0x46000004u;
    CHECK_EQ(rx_dsp_words(&want, &sent, 0, w), 3);
    CHECK_EQ(w[2], 0x46000004u);
    CHECK_EQ(rx_dsp_words(&want, &sent, 0, w), 0);
    want.nr = 0x46000007u;
    CHECK_EQ(rx_dsp_words(&want, &sent, 0, w), 1);
    CHECK_EQ(w[0], 0x46000007u);
    CHECK_EQ(rx_dsp_words(&want, &sent, 1, w), 3);
    for (int i = 0; i < 3; i++)         /* only ever these three words */
        CHECK(w[i] >> 24 == RX_DSP_WORD || w[i] >> 24 == RX_DSP_NB_WORD || w[i] >> 24 == RX_DSP_NR_WORD);
}

/* MULTI > TPF (settings byte tpf, RTTY): its word follows the setting as
 * MULTI shows it (OFF until MULTI's values are saved, as radio_ui.c's
 * multi_settings), with the RTTY page's shift; sent once, again on a
 * resend; nothing else in the settings changes */
static void test_tpf(void)
{
    static const struct { int byte, hz; } shifts[] = {
        { 0, 170 }, { 1, 170 }, { 2, 200 }, { 3, 425 }, { 4, 850 }, { 5, 170 }, { 255, 170 },
    };
    struct rx_dsp want = { -1, 0, 0, 0 }, sent = { -1, 0, 0, 0 };
    uint32_t w[RX_DSP_MAX_WORDS];
    struct settings before;

    CHECK_EQ(rx_dsp_tpf_word(1, 170), 0x5D0280AAu);
    CHECK_EQ(rx_dsp_tpf_word(0, 850), 0x5D020352u);
    CHECK_EQ(rx_dsp_tpf_word(1, 5000), 0x5D028FFFu);   /* held to 12 bits */
    CHECK_EQ(rx_dsp_tpf_word(1, -1), 0x5D028000u);

    memset(&set, 0, sizeof set);
    start(14080000, RADIO_RTTY);
    CHECK_EQ(rx_dsp_tpf, 0x5D0200AAu);  /* a fresh radio: OFF, 170 Hz */
    set.tpf = 1;                        /* not saved by MULTI: still OFF */
    voice_radio_poll();
    CHECK_EQ(rx_dsp_tpf, 0x5D0200AAu);
    set.multi_saved = 1;
    voice_radio_poll();
    CHECK_EQ(rx_dsp_tpf, 0x5D0280AAu);
    for (unsigned i = 0; i < sizeof shifts / sizeof shifts[0]; i++) {
        set.rtty_shift = (uint8_t)shifts[i].byte;
        voice_radio_poll();
        CHECK_EQ(rx_dsp_tpf, 0x5D028000u | (uint32_t)shifts[i].hz);
    }
    set.rtty_shift = 4;
    set.tpf = 2;                        /* a damaged byte: OFF */
    voice_radio_poll();
    CHECK_EQ(rx_dsp_tpf, 0x5D020352u);
    set.tpf = 0;
    before = set;
    voice_radio_poll();
    CHECK_EQ(rx_dsp_tpf, 0x5D020352u);
    CHECK(memcmp(&before, &set, sizeof set) == 0);      /* only read */
    CHECK_EQ(set.tx_enable, 0);

    want.tpf = 0x5D0280AAu;
    CHECK_EQ(rx_dsp_words(&want, &sent, 0, w), 1);
    CHECK_EQ(w[0], 0x5D0280AAu);
    CHECK_EQ(rx_dsp_words(&want, &sent, 0, w), 0);
    want.tpf = 0x5D0200AAu;
    CHECK_EQ(rx_dsp_words(&want, &sent, 0, w), 1);
    CHECK_EQ(w[0], 0x5D0200AAu);
    want.deemph50 = 0;
    want.nb = 0x24077F80u;
    want.nr = 0x46000004u;
    CHECK_EQ(rx_dsp_words(&want, &sent, 1, w), 4);      /* RX_DSP_MAX_WORDS */
    CHECK_EQ(w[3], 0x5D0200AAu);
}

/* The transmit monitor: SET > Voice Modes' MON (byte 869, exactly 1 ON),
 * its level MULTI > MONITOR's (stock's 50 until MULTI's values are saved,
 * at most 100); the 5D 03 word follows; requests kept and refused; it
 * never touches Transmit, the power or PTT */
static void test_monitor(void)
{
    struct rx_dsp want = { .deemph50 = -1 }, sent = { .deemph50 = -1 };
    uint32_t w[RX_DSP_MAX_WORDS];
    struct settings s;
    int m;

    memset(&s, 0, sizeof s);
    for (int v = 0; v < 256; v++) {
        s.vs_monitor = (uint8_t)v;
        CHECK_EQ(voice_set_monitor(&s), v == 1);
    }
    s.monitor = 80;
    CHECK_EQ(voice_set_monitor_level(&s), 50);         /* MULTI not saved: stock's */
    s.multi_saved = 1;
    CHECK_EQ(voice_set_monitor_level(&s), 80);
    s.monitor = 200;
    CHECK_EQ(voice_set_monitor_level(&s), 100);
    CHECK_EQ(rx_dsp_mon_word(1, 50), 0x5D038032u);
    CHECK_EQ(rx_dsp_mon_word(0, 50), 0x5D030032u);
    CHECK_EQ(rx_dsp_mon_word(1, 300), 0x5D038064u);
    CHECK_EQ(rx_dsp_mon_word(1, -3), 0x5D038000u);
    memset(&s, 0, sizeof s);
    CHECK_EQ(voice_set_take(&s, VOICE_REQ(VOICE_REQ_MONITOR, 0, 2), &m), 0);
    CHECK_EQ(s.vs_monitor, 0);
    CHECK_EQ(voice_set_take(&s, VOICE_REQ(VOICE_REQ_MONITOR, 0, 1), &m), 1);
    CHECK_EQ(voice_set_monitor(&s), 1);
    CHECK_EQ(voice_set_take(&s, VOICE_REQ(VOICE_REQ_MONITOR, 0, 0), &m), 1);
    CHECK_EQ(voice_set_monitor(&s), 0);

    memset(&set, 0, sizeof set);
    start(146520000, RADIO_FM);
    CHECK_EQ(rx_dsp_mon, 0x5D030032u);  /* a fresh radio: OFF, 50 % */
    voice_set_req = VOICE_REQ(VOICE_REQ_MONITOR, 0, 1);
    voice_radio_poll();
    voice_radio_poll();
    CHECK_EQ(set.vs_monitor, 1);
    CHECK_EQ(rx_dsp_mon, 0x5D038032u);
    set.multi_saved = 1;                /* as MULTI > MONITOR saves it */
    set.monitor = 70;
    voice_radio_poll();
    CHECK_EQ(rx_dsp_mon, 0x5D038046u);
    start(146520000, RADIO_FM);         /* kept over a power cycle */
    CHECK_EQ(rx_dsp_mon, 0x5D038046u);
    CHECK_EQ(set.tx_enable | set.tx_max_pct | set.rf_power, 0);    /* nothing of transmit */

    want.mon = 0x5D038046u;
    CHECK_EQ(rx_dsp_words(&want, &sent, 0, w), 1);
    CHECK_EQ(w[0], 0x5D038046u);
    CHECK_EQ(rx_dsp_words(&want, &sent, 0, w), 0);
    want.deemph50 = 0;
    want.nb = 0x24077F80u;
    want.nr = 0x46000004u;
    want.tpf = 0x5D0200AAu;
    want.notch = rx_dsp_notch_word(1, 1000, 2);
    want.peak = rx_dsp_peak_word(1, 0);
    want.tone = rx_dsp_tone_word(-3, 5);
    CHECK_EQ(want.notch, 0x5D04A3E8u);
    CHECK_EQ(want.peak, 0x5D058000u);
    CHECK_EQ(want.tone, 0x5D06FD05u);
    CHECK_EQ(rx_dsp_notch_word(0, 99, 7), 0x5D041064u);         /* held; a width not known is MID */
    CHECK_EQ(rx_dsp_notch_word(1, 9000, 0), 0x5D048DACu);
    CHECK_EQ(rx_dsp_tone_word(-9, 9), 0x5D06FB05u);
    CHECK_EQ(rx_dsp_words(&want, &sent, 1, w), RX_DSP_MAX_WORDS);
    for (int i = 0; i < RX_DSP_MAX_WORDS; i++)     /* only the receive options' words */
        CHECK(w[i] >> 24 == RX_DSP_WORD || w[i] >> 24 == RX_DSP_NB_WORD || w[i] >> 24 == RX_DSP_NR_WORD);
}

/* the voice bytes' layout as voice_set.c uses it */
static void test_layout(void)
{
    struct settings s;

    CHECK_EQ((int)sizeof s.vs_agc, VOICE_AGC_MODES);
    CHECK_EQ((int)sizeof s.vs_filter, VOICE_FILTER_MODES);
    CHECK_EQ(VOICE_AGC_MODES, RADIO_AM + 1);
    CHECK_EQ(VOICE_FILTER_MODES, RADIO_WFM + 1);
    CHECK((int)offsetof(struct settings, vs_agc) >= 616);    /* past the hotspot's bytes (int16) */
    CHECK((int)offsetof(struct settings, pad635) + 5 <= 640);  /* below the data modes' bytes */
    CHECK((int)offsetof(struct settings, vs_wfm_mono) >= 728);  /* the second pass: past the data modes' */
}

/* a page leaves a narrow FM channel of the code plug (cp_tune_leave): the
 * VFO's settings are back, the radio is on the channel until its turn */
static void he_leaves(void)
{
    cp_state = CP_BETWEEN;
    set.vs_filter[RADIO_FM] = 3;
}

static void channel_left(void)
{
    for (int late = 0; late < 2; late++) {
        memset(&set, 0, sizeof set);
        start(146580000, RADIO_FM);
        cp_state = CP_ON;               /* the channel's own settings: kept as on the VFO */
        radio_filter(1);
        voice_radio_poll();
        CHECK_EQ(set.vs_filter[RADIO_FM], 2);
        if (late) {                     /* in the middle of the poll, a change on its way to be kept */
            radio_filter(0);
            before_update = he_leaves;
        } else {
            he_leaves();
        }
        voice_radio_poll();
        CHECK(!before_update);
        CHECK_EQ(set.vs_filter[RADIO_FM], 3);
        voice_radio_poll();
        CHECK_EQ(set.vs_filter[RADIO_FM], 3);
        radio_mode_keep(RADIO_FM, 2, -1);       /* the retune, the VFO's own width with it */
        radio_go(146520000, RADIO_FM);
        cp_state = CP_VFO;
        voice_radio_poll();
        CHECK_EQ(set.vs_filter[RADIO_FM], 3);
        radio.filter = 1;               /* on another than FM keeps now: put back by another task while the
                                           radio tuned (cp_tune_leave) */
        voice_radio_poll();
        CHECK_EQ(set.vs_filter[RADIO_FM], 3);
        radio_filter(1);                /* and his FILTER key kept again */
        voice_radio_poll();
        CHECK_EQ(set.vs_filter[RADIO_FM], 2);
    }
}

int main(void)
{
    test_layout();
    test_old_files();
    test_defaults_start();
    test_kept_across_start();
    test_funcs_off_at_start();
    test_requests();
    test_other_saves_stay();
    test_held_still_live();
    test_waiting_not_tracked();
    test_steps();
    test_dpmr();
    test_wfm_tbw();
    test_deemph();
    test_nb();
    test_nr_level();
    test_tpf();
    test_monitor();
    test_nothing_else();
    channel_left();
    return check_done("test_voice_set");
}

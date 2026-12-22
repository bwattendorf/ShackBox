/* SCAN's AUTO channels (app/scanner_found.c): what says a decoder has
 * found its mode, against each decoder as the radio runs it (the modes
 * linked as on the radio: TEST_SRC_scanner_found, as test_dv_area's).
 *
 * Fix 2026-12-22, found on the radio: an AUTO channel on NOAA 162.550
 * (plain FM) stuck in D-STAR, its audio muted, never the "FM, NO SYNC"
 * the docs promise after ~4 s. D-STAR's syncs moved on noise and FM
 * audio, so the try counted as found.
 *
 *   - each mode's own transmission, heard from its start and from points
 *     within it: found within the try (SCNR_TRY_MS);
 *   - then noise of three levels and an FM voice (tones, a syllable
 *     rhythm, a CTCSS tone) into each decoder the scan tries, 0.6 s from a
 *     fresh start as each try is, the counts as those signals left them:
 *     never found;
 *   - scanner_detect over 20 channels of a weak FM voice, each try's
 *     "synced" from the decoder of the mode the radio is in: each FM, NO
 *     SYNC within 5 s. */
#include <math.h>
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "modes.h"
#include "dv_area.h"
#include "settings.h"
#include "call_rx.h"
#include "radio.h"
#include "../app/dv_set.h"
#include "../app/scanner.c"
#include "../app/scanner_found.h"

struct dv_rx_seen dv_rx_seen;

void settings_get(struct settings *s)
{
    memset(s, 0, sizeof *s);
    memcpy(s->my_call, "N0CALL", 7);
}

int call_rx_post(int type, const uint8_t *p, int n)
{
    return 0;
}

int dv_sql_open(int dsql, const char *ur, const char *my, int flag1)
{
    return 1;
}

void dv_set_read(int *dsql, char my[16])
{
    *dsql = 0;
    memset(my, 0, 16);
}

static const int order[] = { RADIO_P25, RADIO_DMR, RADIO_NXDN96, RADIO_NXDN48, RADIO_YSF, RADIO_DV };
#define N_ORDER ((int)(sizeof order / sizeof order[0]))
#define TRY_N   (LINK_RATE * SCNR_TRY_MS / 1000)
#define AIR_N   (LINK_RATE * 8)
#define TRIES   200                     /* tries of each kind, each mode */

static const struct dv_mode *decoder(int mode)
{
    switch (mode) {
    case RADIO_P25:    return &dv_p25;
    case RADIO_DMR:    return &dv_dmr;
    case RADIO_NXDN96: return &dv_nxdn96;
    case RADIO_NXDN48: return &dv_nxdn48;
    case RADIO_YSF:    return &dv_ysf;
    default:           return &dv_dstar;
    }
}

static unsigned long long seed = 88172645463325252ull;

static double uni(void)
{
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return ((seed >> 11) + 0.5) / 9007199254740992.0;
}

static double gauss(void)
{
    return sqrt(-2.0 * log(uni())) * cos(2.0 * M_PI * uni());
}

static int16_t disc(double hz)          /* a frequency, as the discriminator gives it */
{
    double v = hz * LINK_DISC_PER_HZ;

    return (int16_t)(v > 32767.0 ? 32767.0 : v < -32767.0 ? -32767.0 : v);
}

/* sample @n of what an analogue channel gives: @kind 0..2 noise (an empty
 * channel's 4 kHz RMS, 2.5, 1 kHz), 3 an FM voice, 4 the voice weak (a
 * hiss of 2 kHz RMS with it, as NOAA's was) */
static int16_t analog(int kind, uint32_t n)
{
    static const double sd[3] = { 4000.0, 2500.0, 1000.0 };
    double t = (double)n / LINK_RATE, env;

    if (kind < 3)
        return disc(sd[kind] * gauss());
    if (kind == 4)
        return disc((double)analog(3, n) / LINK_DISC_PER_HZ + 2000.0 * gauss());
    env = 0.5 + 0.5 * sin(2.0 * M_PI * 4.0 * t);
    return disc(3000.0 * env * (0.5 * sin(2.0 * M_PI * 220.0 * t) + 0.3 * sin(2.0 * M_PI * 660.0 * t + 1.0) +
                                0.2 * sin(2.0 * M_PI * 1800.0 * t)) +
                600.0 * sin(2.0 * M_PI * 100.0 * t) + 300.0 * gauss());
}

/* @mode's decoder from a fresh start on @n samples of @x, asked every
 * 10 ms as scanner_ui.c's detect() is (from the count before the start,
 * as the voc task starts the decoder after the gui task has noted it): 1
 * if found */
static int try_on(int mode, const int16_t *x, int n)
{
    const struct dv_mode *m = decoder(mode);
    uint32_t from = scanner_found_count(mode);
    int i, found = 0;

    m->rx_start();
    for (i = 0; i < n; i += 240) {
        m->rx_samples(&x[i], n - i < 240 ? n - i : 240);
        found |= scanner_found(mode, from);
    }
    return found;
}

static int16_t x[TRY_N], air[AIR_N];

static void no_found_on_analog(void)
{
    for (int k = 0; k < N_ORDER; k++) {
        int found[5] = { 0, 0, 0, 0, 0 };

        for (int kind = 0; kind < 5; kind++)
            for (int t = 0; t < TRIES; t++) {
                for (int i = 0; i < TRY_N; i++)
                    x[i] = analog(kind, (uint32_t)(t * TRY_N + i));
                found[kind] += try_on(order[k], x, TRY_N);
            }
        printf("mode %d, tries found of %d: noise 4k %d, 2.5k %d, 1k %d, FM voice %d, weak %d\n", order[k], TRIES,
               found[0], found[1], found[2], found[3], found[4]);
        for (int kind = 0; kind < 5; kind++)
            CHECK_EQ(found[kind], 0);
    }
}

/* a voice of sorts for the transmitters */
static int16_t mic(int i)
{
    float t = (float)i / LINK_AUDIO_RATE;
    float env = 0.5f + 0.5f * sinf(2.0f * 3.14159265f * 3.0f * t);

    return (int16_t)(8000.0f * env * (sinf(2.0f * 3.14159265f * 300.0f * t) +
                                      0.5f * sinf(2.0f * 3.14159265f * 1100.0f * t)));
}

static void found_on_own(void)
{
    for (int k = 0; k < N_ORDER; k++) {
        const struct dv_mode *m = decoder(order[k]);
        int n = 0, i, missed = 0, tries = 0;

        m->rx_start();                  /* the link: a new mode (the modes share their area) */
        m->tx_start();
        for (i = 0; i < LINK_AUDIO_RATE * 7 && n + LINK_TX_PER <= AIR_N; i++) {
            if (i == LINK_AUDIO_RATE * 6)
                m->tx_stop();
            if (!m->tx_sample(i < LINK_AUDIO_RATE * 6 ? mic(i) : 0, &air[n]))
                break;
            n += LINK_TX_PER;
        }
        for (i = 0; i < n; i++)
            air[i] = (int16_t)((float)air[i] * (LINK_DEV_FULL / 32767.0f * LINK_DISC_PER_HZ));
        /* from its start, and late, every 0.1 s into its first 4 s */
        for (int off = 0; off <= LINK_RATE * 4 && off + TRY_N <= n; off += LINK_RATE / 10) {
            tries++;
            missed += !try_on(order[k], &air[off], TRY_N);
        }
        printf("mode %d, its own signal: %d of %d tries found\n", order[k], tries - missed, tries);
        CHECK(tries >= 40);
        CHECK_EQ(missed, 0);
    }
}

/* scanner_detect on an AUTO channel of a weak FM voice, as scanner_ui.c's
 * detect() drives it: the radio in the mode asked 100 ms later, the
 * decoder of the mode it is in fed, "synced" from scanner_found. One
 * channel from sample @n0 of the voice: 1 if it ended FM, NO SYNC with
 * each mode tried once, within 5 s */
static int detect_once(uint32_t n0, int *dv)
{
    static struct scanner_list l;
    static struct scanner sc;
    struct scanner_cfg cfg;
    struct scanner_rd rd;
    const char *text = "162.55,AUTO,WX AUTO TEST,WX\n";
    int mode_now = RADIO_FM, want, det_mode = RADIO_FM, asked = 0;
    uint32_t now = 0, asked_at = 0, from = 0, n = n0;
    int16_t chunk[LINK_RATE / 100];

    scanner_rd_init(&rd, &l, 0);
    scanner_rd_feed(&rd, text, (int)strlen(text));
    scanner_rd_end(&rd);
    if (l.n != 1 || !(l.ch[0].flags & SCNR_AUTO))
        return 0;
    scanner_cfg_default(&cfg);
    scanner_init(&sc, &l, &cfg);
    sc.state = SCNR_RECEIVING;          /* the channel's squelch open: a reception */
    sc.cur = 0;
    sc.det = 0;
    want = scanner_ch_mode(&l.ch[0]);   /* tuned in its mode, as the scan does */
    for (; now < 10000 && sc.det != 2; now += 10) {
        int mode;

        if (want >= 0 && now - asked_at >= 100) {
            mode_now = want;
            want = -1;
        }
        if (mode_now != det_mode) {     /* the radio came to a mode: its count from here */
            det_mode = mode_now;
            from = scanner_found_count(mode_now);
            if (RADIO_MODE_DV(mode_now))
                decoder(mode_now)->rx_start();
        }
        for (int i = 0; i < (int)(sizeof chunk / sizeof chunk[0]); i++)
            chunk[i] = analog(4, n++);
        if (RADIO_MODE_DV(mode_now))
            decoder(mode_now)->rx_samples(chunk, (int)(sizeof chunk / sizeof chunk[0]));
        if (scanner_detect(&sc, now, mode_now, scanner_found(mode_now, from), &mode)) {
            want = mode;
            asked_at = now;
            asked++;
        }
    }
    *dv += sc.det == 2 && !(l.ch[0].flags & SCNR_ANALOG) && l.ch[0].mode == RADIO_DV;
    return sc.det == 2 && (l.ch[0].flags & SCNR_ANALOG) && scanner_ch_mode(&l.ch[0]) == RADIO_FM &&
           now <= 5000 && asked == N_ORDER;
}

static void detect_on_analog(void)
{
    int fm = 0, dv = 0, runs = 20;

    for (int k = 0; k < runs; k++)
        fm += detect_once((uint32_t)k * LINK_RATE * 7, &dv);
    printf("weak FM channels: %d of %d ended FM, NO SYNC; %d kept in D-STAR\n", fm, runs, dv);
    CHECK_EQ(fm, runs);
    CHECK_EQ(dv, 0);
}

int main(void)
{
    /* their own signals first: the counts left from them are the ones a
     * try on an analogue channel starts from, as on the radio */
    found_on_own();
    no_found_on_analog();
    detect_on_analog();
    return check_done("test_scanner_found");
}

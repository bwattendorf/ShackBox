/* The scanner's AUTO search (app/scanner_ui.c) keeps a digital mode once it
 * is "found", through scanner_found_count (app/scanner_found.c). This checks
 * that counter is raised by a real decode and NOT by FM voice or noise:
 *
 *  - A real D-STAR / DMR / YSF stream from the mode's own encoder, received
 *    back by the mode's own receiver, raises scanner_found_count (so a real
 *    digital signal is still found).
 *  - FM voice (a tone) and random noise fed to each digital receiver never
 *    raise it, even though the D-STAR / DMR raw bit-sync counters DO rise on
 *    the noise (which is why the old AUTO search stuck on "AUTO DV" on an
 *    analog FM channel such as NOAA 162.550).
 *
 * The modes are linked as on the radio (Makefile, TEST_SRC_scanner_auto, as
 * test_dv_area). Call signs and IDs are placeholders (W1BAW the station).
 * Receive only: nothing here keys the radio. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "modes.h"
#include "dv_area.h"
#include "dv_filter.h"
#include "dv_feed.h"
#include "dv_call.h"
#include "settings.h"
#include "radio.h"
#include "dmr.h"
#include "dstar.h"
#include "nxdn.h"
#include "p25.h"
#include "ysf.h"
#include "../app/dv_set.h"
#include "../app/scanner_found.h"

#define MIC_N  (LINK_AUDIO_RATE * 1)
#define TAIL_N (LINK_AUDIO_RATE * 2)
#define AIR_N  ((MIC_N + TAIL_N) * LINK_TX_PER)

struct dv_rx_seen dv_rx_seen;
static struct settings saved;
static int16_t air[AIR_N];

void settings_get(struct settings *s) { *s = saved; }
int call_rx_post(int type, const uint8_t *p, int n) { (void)type; (void)p; (void)n; return 0; }
int dv_sql_open(int dsql, const char *ur, const char *my, int flag1)
{
    (void)dsql; (void)ur; (void)my; (void)flag1;
    return 1;
}
void dv_set_read(int *dsql, char my[16]) { *dsql = 0; memset(my, 0, 16); }

static void stats_clear(void)
{
    memset(&p25_stats, 0, sizeof p25_stats);
    memset(&dmr_stats, 0, sizeof dmr_stats);
    memset(&nxdn_stats, 0, sizeof nxdn_stats);
    memset(&ysf_stats, 0, sizeof ysf_stats);
    memset(&dstar_stats, 0, sizeof dstar_stats);
}

/* @m transmits with its own encoder (no network feed) and receives itself;
 * scanner_found_count(@mode) after */
static uint32_t real_stream(const struct dv_mode *m, int mode)
{
    int n = 0, i;

    stats_clear();
    m->rx_start();
    dv_feed = 0;
    m->tx_start();
    for (i = 0; i < MIC_N + TAIL_N; i++) {
        if (i == MIC_N)
            m->tx_stop();
        if (!m->tx_sample(0, &air[n]))
            break;
        n += LINK_TX_PER;
    }
    CHECK(i < MIC_N + TAIL_N);                   /* it stopped on its own */
    m->rx_start();
    for (i = 0; i < n; i++)
        air[i] = (int16_t)((float)air[i] * (LINK_DEV_FULL / 32767.0f * LINK_DISC_PER_HZ));
    for (i = 0; i < n; i += 256)
        m->rx_samples(&air[i], n - i < 256 ? n - i : 256);
    for (i = 0; i < 4 * LINK_RATE / 256; i++) {  /* quiet after: the call ends */
        static int16_t q[256];
        memset(q, 0, sizeof q);
        m->rx_samples(q, 256);
    }
    return scanner_found_count(mode);
}

static uint32_t seed = 0x1234567u;
static int16_t noise_sample(void)
{
    seed = seed * 1103515245u + 12345u;         /* a fixed, deterministic PRNG */
    return (int16_t)((int)((seed >> 8) & 0x7FFFu) - 16384);
}

/* @sec seconds of noise or an FM tone to @m's receiver (24 kHz discriminator);
 * scanner_found_count(@mode) after */
static uint32_t feed_fm(const struct dv_mode *m, int mode, int sec, int tone)
{
    static int16_t buf[256];
    long total = (long)sec * LINK_RATE, done = 0;
    double ph = 0.0;

    seed = 0x1234567u;                           /* the same canonical input for each mode */
    stats_clear();
    m->rx_start();
    while (done < total) {
        int k = (int)(total - done < 256 ? total - done : 256);
        for (int i = 0; i < k; i++) {
            if (tone) {                          /* ~1 kHz FM voice, swinging deviation */
                ph += 2.0 * 3.14159265 * 1000.0 / LINK_RATE;
                buf[i] = (int16_t)(3000.0 * (0.6 + 0.4 * (double)noise_sample() / 16384.0)
                                   * __builtin_sin(ph));
            } else {
                buf[i] = noise_sample();
            }
        }
        m->rx_samples(buf, k);
        done += k;
    }
    return scanner_found_count(mode);
}

int main(void)
{
    uint32_t found;

    memset(&saved, 0, sizeof saved);
    memcpy(saved.my_call, "W1BAW", 6);
    saved.dmr_id = 3176424;
    dv_voice = 0;
    dv_call_tap = 0;

    /* a real D-STAR stream is found */
    found = real_stream(&dv_dstar, RADIO_DV);
    CHECK(dstar_stats.voice > 0);                /* it really decoded */
    CHECK(found > 0);

    /* noise fed to the D-STAR receiver: the raw bit-sync DOES tick up (the
     * bug's cause), but found stays 0, so the AUTO search will not stick */
    found = feed_fm(&dv_dstar, RADIO_DV, 15, 0);
    CHECK(dstar_stats.syncs > 0);                /* proves noise fakes the raw sync */
    CHECK_EQ(dstar_stats.voice, 0u);
    CHECK_EQ(dstar_stats.headers - dstar_stats.headers_bad, 0u);
    CHECK_EQ(found, 0u);                         /* FAILS if found_count used raw syncs */

    /* FM voice (a tone): never found */
    found = feed_fm(&dv_dstar, RADIO_DV, 6, 1);
    CHECK_EQ(found, 0u);

    /* the same false-found risk for the other AUTO modes: a real stream is
     * found, noise never is */
    found = real_stream(&dv_dmr, RADIO_DMR);
    CHECK(dmr_stats.voice + dmr_stats.headers > 0);
    CHECK(found > 0);
    found = feed_fm(&dv_dmr, RADIO_DMR, 15, 0);
    CHECK_EQ(found, 0u);
    found = feed_fm(&dv_dmr, RADIO_DMR, 6, 1);
    CHECK_EQ(found, 0u);

    found = real_stream(&dv_ysf, RADIO_YSF);
    CHECK(ysf_stats.fichs > 0);
    CHECK(found > 0);
    found = feed_fm(&dv_ysf, RADIO_YSF, 15, 0);
    CHECK_EQ(found, 0u);

    /* P25: strong (NID + NAC), never found on noise or a tone */
    found = feed_fm(&dv_p25, RADIO_P25, 15, 0);
    CHECK_EQ(found, 0u);
    found = feed_fm(&dv_p25, RADIO_P25, 6, 1);
    CHECK_EQ(found, 0u);

    /* NXDN: found counts only AMBE voice and the CRC-12 FACCH, not the raw
     * frame hunt or the CRC-6 SACCH. An FM tone (an analog station, the bug's
     * scenario) gives nothing. NXDN's per-frame CRCs are short, so a lone
     * stray can clear on pure white noise, which is harsher than any
     * band-limited FM station; that residual is noted in docs/cloud/
     * scanner-fixes.md, so this does not assert found == 0 on white noise for
     * NXDN the way it does for the strongly-coded modes above. */
    found = feed_fm(&dv_nxdn96, RADIO_NXDN96, 6, 1);
    CHECK_EQ(found, 0u);
    found = feed_fm(&dv_nxdn48, RADIO_NXDN48, 6, 1);
    CHECK_EQ(found, 0u);

    /* a mode with no AUTO receiver: 0 */
    CHECK_EQ(scanner_found_count(RADIO_FM), 0u);
    CHECK_EQ(scanner_found_count(RADIO_USB), 0u);

    return check_done("test_scanner_auto");
}

/* A stand-in for shackbox-modes' P25 trunk following (shackbox_p25t.h),
 * for the simulator, which links no Rust library. Not the library: it
 * keeps the control channels, talk groups and ranges the page gives it,
 * says "hunting" while started and "idle" when stopped, decodes nothing,
 * never asks to tune and reports no event, so the SCANNER's trunk view
 * shows what it shows on the radio with no P25 system in reach. The
 * library's own rules are tested in shackbox-modes (crates/p25trunk) and
 * through its PC build by tests/test_p25_trunk.c. Without this file the
 * simulator did not link after the trunk-following merge (2026-12-22), so
 * tools/test_sim_all_pages.py could not run (found 2026-12-23). */
#include <string.h>
#include "shackbox_p25t.h"

#define CC_MAX 8
#define TG_MAX 64
#define RANGE_MAX 6

static uint32_t cc[CC_MAX];
static int n_cc, n_tg, n_range, started;
static uint32_t nac;

void sbx_p25t_init(void)
{
    n_cc = n_tg = n_range = started = 0;
    nac = 0;
}

int sbx_p25t_cc_add(uint32_t freq_hz)
{
    if (!freq_hz || n_cc >= CC_MAX)
        return 0;
    cc[n_cc++] = freq_hz;
    return 1;
}

void sbx_p25t_cc_clear(void)
{
    n_cc = 0;
    started = 0;
}

int sbx_p25t_tg_add(uint32_t tg, int priority, int lockout)
{
    (void)priority, (void)lockout;
    if (!tg || n_tg >= TG_MAX)
        return 0;
    n_tg++;
    return 1;
}

void sbx_p25t_tg_clear(void)
{
    n_tg = 0;
}

void sbx_p25t_follow_unlisted(int on)
{
    (void)on;
}

void sbx_p25t_set_nac(uint32_t v)
{
    nac = v;
}

void sbx_p25t_set_times(uint32_t hang_ms, uint32_t voice_timeout_ms, uint32_t cc_lost_ms,
                        uint32_t hunt_dwell_ms)
{
    (void)hang_ms, (void)voice_timeout_ms, (void)cc_lost_ms, (void)hunt_dwell_ms;
}

void sbx_p25t_set_polarity(int p)
{
    (void)p;
}

int sbx_p25t_block_add(uint32_t lo_hz, uint32_t hi_hz)
{
    return lo_hz < hi_hz;
}

int sbx_p25t_rx_range_add(uint32_t lo_hz, uint32_t hi_hz)
{
    if (lo_hz >= hi_hz || n_range >= RANGE_MAX)
        return 0;
    n_range++;
    return 1;
}

void sbx_p25t_rx_range_clear(void)
{
    n_range = 0;
}

void sbx_p25t_start(uint32_t now_ms)
{
    (void)now_ms;
    started = n_cc > 0;
}

void sbx_p25t_stop(void)
{
    started = 0;
}

int sbx_p25t_rx(const int16_t *disc, int n, uint32_t now_ms)
{
    (void)disc, (void)n, (void)now_ms;
    return 0;
}

void sbx_p25t_voice_algid(int algid, int kid, uint32_t now_ms)
{
    (void)algid, (void)kid, (void)now_ms;
}

int sbx_p25t_poll(uint32_t now_ms, struct sbx_p25t_tune *out)
{
    (void)now_ms;
    if (out)
        memset(out, 0, sizeof *out);
    return 0;                           /* never a tune: nothing heard */
}

int sbx_p25t_event(struct sbx_p25t_event *out)
{
    if (out)
        memset(out, 0, sizeof *out);
    return 0;
}

void sbx_p25t_status(struct sbx_p25t_status *out)
{
    if (!out)
        return;
    memset(out, 0, sizeof *out);
    out->state = started ? 1 : 0;       /* hunting, as with no system in reach */
    out->nac = (uint16_t)nac;
    out->cc_hz = started ? cc[0] : 0;
}

int sbx_p25t_iden(int i, uint32_t *base_hz, uint32_t *spacing_hz)
{
    (void)i;
    if (base_hz)
        *base_hz = 0;
    if (spacing_hz)
        *spacing_hz = 0;
    return 0;
}

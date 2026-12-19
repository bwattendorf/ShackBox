/* The DV modes' transmit settings on the air (modes/dv_tx.h): each mode's
 * transmission, made by its own tx_start/tx_sample as the voc task runs
 * them, received back by its own receiver, says what was sent. Locked
 * (the bench switches 0, as built): the values upstream always sent,
 * whatever is saved. Unlocked: the saved choice, each field (DMR's talk
 * group, private call and colour code; YSF's DG-ID and destination; P25's
 * NAC and talk group; NXDN's RAN and group; M17's CAN and destination).
 * Locked again: the fixed values again. The modes are linked as on the
 * radio (Makefile, TEST_SRC_dv_tx_air, as test_dv_area). */
#include <math.h>
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "modes.h"
#include "dv_area.h"
#include "dv_filter.h"
#include "dv_tx.h"
#include "settings.h"
#include "call_rx.h"
#include "../app/dv_set.h"

#define MIC_N  (LINK_AUDIO_RATE * 1)
#define TAIL_N (LINK_AUDIO_RATE * 2)
#define AIR_N  ((MIC_N + TAIL_N) * LINK_TX_PER)
#define PI     3.14159265f

struct dv_rx_seen dv_rx_seen;
static struct settings saved;
static int16_t air[AIR_N];

void settings_get(struct settings *s)
{
    *s = saved;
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

static int16_t mic(int i)
{
    float t = (float)i / LINK_AUDIO_RATE;

    return (int16_t)(6000.0f * sinf(2.0f * PI * 400.0f * t));
}

/* mode @m transmits and receives itself; what dv_heard[@h] says then */
static const struct dv_heard *run(const struct dv_mode *m, int h)
{
    int n = 0, i;

    memset(&dv_heard[h], 0, sizeof dv_heard[h]);
    dv_heard[h].code = -1;
    m->rx_start();
    m->tx_start();
    for (i = 0; i < MIC_N + TAIL_N; i++) {
        if (i == MIC_N)
            m->tx_stop();
        if (!m->tx_sample(i < MIC_N ? mic(i) : 0, &air[n]))
            break;
        n += LINK_TX_PER;
    }
    CHECK(i < MIC_N + TAIL_N);
    m->rx_start();
    for (i = 0; i < n; i++)
        air[i] = (int16_t)((float)air[i] * (LINK_DEV_FULL / 32767.0f * LINK_DISC_PER_HZ));
    for (i = 0; i < n; i += 256)
        m->rx_samples(&air[i], n - i < 256 ? n - i : 256);
    return &dv_heard[h];
}

static void base(void)
{
    memset(&saved, 0, sizeof saved);
    memcpy(saved.my_call, "N0CALL", 7);
    saved.dmr_id = 1234567;
    saved.p25_id = 123456;
    saved.nxdn_id = 1234;
}

/* a choice unlike every fixed value */
static void choose(void)
{
    struct dv_tx_cfg c;

    dv_tx_fixed(&c);
    CHECK_EQ(dv_tx_set(&c, DVTX_F_DMR_TG, 3100), 0);
    CHECK_EQ(dv_tx_set(&c, DVTX_F_DMR_CC, 7), 0);
    CHECK_EQ(dv_tx_set(&c, DVTX_F_YSF_DGID, 42), 0);
    CHECK_EQ(dv_tx_set_text(&c, DVTX_F_YSF_DST, "K1ABC"), 0);
    CHECK_EQ(dv_tx_set(&c, DVTX_F_P25_NAC, 0x123), 0);
    CHECK_EQ(dv_tx_set(&c, DVTX_F_P25_TG, 10100), 0);
    CHECK_EQ(dv_tx_set(&c, DVTX_F_NXDN_RAN, 23), 0);
    CHECK_EQ(dv_tx_set(&c, DVTX_F_NXDN_GRP, 4321), 0);
    CHECK_EQ(dv_tx_set(&c, DVTX_F_M17_CAN, 9), 0);
    CHECK_EQ(dv_tx_set_text(&c, DVTX_F_M17_DST, "K1ABC"), 0);
    dv_tx_store(&c, &saved);
}

static void fixed_heard(void)
{
    const struct dv_heard *h;

    h = run(&dv_dmr, DVF_DMR);
    CHECK_EQ(h->code, DV_TX_DMR_CC_FIXED);
    CHECK_EQ(h->ids, 1);
    CHECK_EQ(h->group, 1);
    CHECK_EQ(h->dst, (uint32_t)DV_TX_DMR_TG_FIXED);
    CHECK_EQ(h->src, 1234567u);
    h = run(&dv_ysf, DVF_YSF);
    CHECK_EQ(h->code, DV_TX_YSF_DGID_FIXED);
    CHECK_STR(h->dst_call, "**********");
    CHECK_STR(h->src_call, "N0CALL");
    h = run(&dv_p25, DVF_P25);
    CHECK_EQ(h->code, DV_TX_P25_NAC_FIXED);
    CHECK_EQ(h->dst, (uint32_t)DV_TX_P25_TG_FIXED);
    CHECK_EQ(h->group, 1);
    h = run(&dv_nxdn48, DVF_NXDN);
    CHECK_EQ(h->code, DV_TX_NXDN_RAN_FIXED);
    CHECK_EQ(h->dst, (uint32_t)DV_TX_NXDN_GRP_FIXED);
    CHECK_EQ(h->group, 1);
    h = run(&dv_m17, DVF_M17);
    CHECK_EQ(h->code, DV_TX_M17_CAN_FIXED);
    CHECK_STR(h->src_call, "N0CALL");
    CHECK_STR(h->dst_call, "ALL");
}

int main(void)
{
    const struct dv_heard *h;

    /* nothing saved, locked: what was always sent */
    dv_tx_lock_all();
    base();
    fixed_heard();
    /* a choice saved, every mode still locked: the same */
    choose();
    fixed_heard();
    /* unlocked: the choice */
    for (int m = 0; m < DVTX_N; m++)
        CHECK_EQ(dv_tx_unlock(m, 1, 1), 0);
    h = run(&dv_dmr, DVF_DMR);
    CHECK_EQ(h->code, 7);
    CHECK_EQ(h->group, 1);
    CHECK_EQ(h->dst, 3100u);
    h = run(&dv_ysf, DVF_YSF);
    CHECK_EQ(h->code, 42);
    CHECK_STR(h->dst_call, "K1ABC");
    CHECK_STR(h->src_call, "N0CALL");
    h = run(&dv_p25, DVF_P25);
    CHECK_EQ(h->code, 0x123);
    CHECK_EQ(h->dst, 10100u);
    h = run(&dv_nxdn96, DVF_NXDN);
    CHECK_EQ(h->code, 23);
    CHECK_EQ(h->dst, 4321u);
    h = run(&dv_m17, DVF_M17);
    CHECK_EQ(h->code, 9);
    CHECK_STR(h->dst_call, "K1ABC");
    /* DMR's contact: a private call to it in place of the group call */
    saved.dvtx_dmr_contact = 3125555;
    h = run(&dv_dmr, DVF_DMR);
    CHECK_EQ(h->group, 0);
    CHECK_EQ(h->dst, 3125555u);
    CHECK_EQ(h->src, 1234567u);
    saved.dvtx_dmr_contact = 0;
    /* locked again (the console's "dvtx lock"): the fixed values again */
    for (int m = 0; m < DVTX_N; m++)
        CHECK_EQ(dv_tx_unlock(m, 0, 0), 0);
    fixed_heard();
    return check_done("test_dv_tx_air");
}

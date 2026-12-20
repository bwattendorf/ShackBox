/* nt_tx.c: Network Terminal mode's voice frames into each network's
 * packets, read back with each protocol's own parser and the radio's own
 * layer 2 (hbp_parse + hs_dmr_rx, ysfn_parse + hs_ysf_rx, m17n_parse,
 * dextra_parse): every frame arrives, in order, with our call / IDs, the
 * start first and the end flag on the end only. Talks of 0, 1, 2 and 37
 * frames (not a multiple of 2, 3 or 5). Call signs and IDs are placeholders. */
#include "host.h"
#include "dmr_l2.h"
#include "ysf_core.h"
#include "m17_core.h"
#include "dstar_core.h"
#include "ambe.h"
#include "../app/hs_frame.c"
#include "../app/nt_tx.c"

#define NF 37
#define PK_MAX 64

static uint8_t frames[NF][9];
static uint8_t pk[PK_MAX][NT_PKT_MAX];
static int pk_n[PK_MAX], npk, overflow;

static void collect(void *arg, const uint8_t *p, int n)
{
    (void)arg;
    if (npk >= PK_MAX || n > NT_PKT_MAX) {
        overflow++;
        return;
    }
    memcpy(pk[npk], p, (unsigned)n);
    pk_n[npk++] = n;
}

static void make_frames(int dstar)
{
    uint32_t x = 777;

    for (int k = 0; k < NF; k++) {
        uint8_t d[49];

        for (int i = 0; i < 49; i++) {
            x = x * 1103515245u + 12345u;
            d[i] = (uint8_t)(x >> 16 & 1);
        }
        if (dstar)
            ambe_dstar_encode_frame(d, frames[k]);
        else
            ambe_encode_frame(d, frames[k]);
    }
}

static void ctx(struct nt_tx_ctx *x, int net)
{
    memset(x, 0, sizeof *x);
    x->net = (uint8_t)net;
    format(x->call, sizeof x->call, "%s", "W1BAW");
    format(x->ref, sizeof x->ref, "%s", "XRF012");
    x->mod = 'C';
    x->src = 1234567;
    x->dst = 91;
    x->rptr = 123456701;
    x->slot = 2;
    x->cc = 1;
}

static void run(int net, int nf, uint32_t stream)
{
    static struct nt_tx t;
    struct nt_tx_ctx x;

    ctx(&x, net);
    npk = overflow = 0;
    nt_tx_begin(&t, &x, stream);
    for (int k = 0; k < nf; k++)
        nt_tx_frame(&t, frames[k], collect, 0);
    nt_tx_end(&t, collect, 0);
    CHECK_EQ(overflow, 0);
    CHECK_EQ(t.packets, npk);
}

static void dmr(int nf)
{
    uint8_t got[NF + 3][9], f[3][9];
    int n_got = 0, hdr = 0, term = 0, order_ok = 1;

    run(HSN_DMR, nf, 0xABCD1234u);
    if (!nf) {
        CHECK_EQ(npk, 0);
        return;
    }
    CHECK_EQ(npk, 2 + (nf + 2) / 3);    /* header, the bursts, the terminator */
    for (int i = 0; i < npk; i++) {
        struct hbp_dmrd d;
        uint32_t v, src = 0, dst = 0;
        int group = 0;
        enum hs_dmr_kind k;

        CHECK_EQ(pk_n[i], HBP_DMRD_LEN);
        CHECK_EQ(hbp_parse(pk[i], pk_n[i], 123456701, &v, &d), HBP_DMRD);
        CHECK_EQ(d.src, 1234567);
        CHECK_EQ(d.dst, 91);
        CHECK_EQ(d.rptr, 123456701);
        CHECK_EQ(d.slot, 2);
        CHECK_EQ(d.priv, 0);
        CHECK_EQ(d.stream, 0xABCD1234u);
        if (d.seq != i)
            order_ok = 0;
        k = hs_dmr_rx(d.burst, d.frame_type, d.dtype, f, &src, &dst, &group);
        if (i == 0) {
            CHECK_EQ(k, HSD_HEADER);
            CHECK_EQ(src, 1234567);
            CHECK_EQ(dst, 91);
            CHECK_EQ(group, 1);
            hdr++;
        } else if (i == npk - 1) {
            CHECK_EQ(k, HSD_TERM);
            CHECK_EQ(src, 1234567);
            term++;
        } else {
            CHECK_EQ(k, HSD_VOICE);
            CHECK_EQ(d.dtype, (i - 1) % 6);                 /* A..F */
            CHECK_EQ(d.frame_type, (i - 1) % 6 ? HBP_FT_VOICE : HBP_FT_VOICE_SYNC);
            for (int j = 0; j < 3; j++)
                memcpy(got[n_got++], f[j], 9);
        }
    }
    CHECK_EQ(order_ok, 1);
    CHECK_EQ(hdr, 1);
    CHECK_EQ(term, 1);
    CHECK_EQ(n_got, (nf + 2) / 3 * 3);
    for (int k = 0; k < nf; k++)
        CHECK(!memcmp(got[k], frames[k], 9));
    for (int k = nf; k < n_got; k++)
        CHECK(!memcmp(got[k], frames[nf - 1], 9));         /* padded with the last */
}

static void ysf(int nf)
{
    uint8_t got[NF + 5][9], v[5][9];
    int n_got = 0;

    run(HSN_YSF, nf, 1);
    if (!nf) {
        CHECK_EQ(npk, 0);
        return;
    }
    CHECK_EQ(npk, 2 + (nf + 4) / 5);
    for (int i = 0; i < npk; i++) {
        char room[YSFN_CALL + 1], src[11];
        struct ysfn_data d;
        int h = 0, t = 0, n;

        CHECK_EQ(pk_n[i], YSFN_DATA_LEN);
        CHECK_EQ(ysfn_parse(pk[i], pk_n[i], room, &d), YSFN_DATA);
        CHECK_STR(d.gw, "W1BAW");
        CHECK_STR(d.src, "W1BAW");
        CHECK_STR(d.dst, "ALL");
        CHECK_EQ(d.counter, i);
        CHECK_EQ(d.end, i == npk - 1);
        n = hs_ysf_rx(hs_ysf_rx_get(), d.frame, v, src, &h, &t);
        if (i == 0) {
            CHECK_EQ(h, 1);
            CHECK_STR(src, "W1BAW");
        } else if (i == npk - 1) {
            CHECK_EQ(t, 1);
        } else {
            CHECK_EQ(n, 5);
            for (int j = 0; j < n; j++)
                memcpy(got[n_got++], v[j], 9);
        }
    }
    CHECK_EQ(n_got, (nf + 4) / 5 * 5);
    for (int k = 0; k < nf; k++)
        CHECK(!memcmp(got[k], frames[k], 9));
}

static void m17(int nf)
{
    uint8_t c2[NF][8];
    int n_got = 0, last_n = 0;

    for (int k = 0; k < NF; k++)
        memcpy(c2[k], frames[k], 8);
    {
        static struct nt_tx t;
        struct nt_tx_ctx x;

        ctx(&x, HSN_M17);
        npk = overflow = 0;
        nt_tx_begin(&t, &x, 0x5A5A);
        for (int k = 0; k < nf; k++)
            nt_tx_frame(&t, c2[k], collect, 0);
        nt_tx_end(&t, collect, 0);
    }
    CHECK_EQ(npk, (nf + 1) / 2);
    for (int i = 0; i < npk; i++) {
        struct m17n_stream s;
        char src[10];

        CHECK_EQ(pk_n[i], M17N_STREAM_LEN);
        CHECK_EQ(m17n_parse(pk[i], pk_n[i], &s), M17N_STREAM);
        CHECK_EQ(s.id, 0x5A5A);
        CHECK_EQ(s.fn, i);
        last_n += s.last;
        CHECK_EQ(s.last, i == npk - 1);
        hs_m17_src(s.lich, src);
        CHECK_STR(src, "W1BAW");
        for (int j = 0; j < 2; j++, n_got++)
            CHECK(!memcmp(s.payload + 8 * j, c2[n_got < nf ? n_got : nf - 1], 8));
    }
    CHECK_EQ(last_n, nf ? 1 : 0);
}

static void dstar(int nf)
{
    char call8[DEXTRA_CALL_LEN + 1];
    int last_n = 0;

    make_frames(1);
    run(HSN_DEXTRA, nf, 0x1234);
    dextra_call8("W1BAW", call8);
    CHECK_EQ(npk, nf ? 1 + nf : 0);
    for (int i = 0; i < npk; i++) {
        struct dsvt v;
        enum dextra_kind k = dextra_parse(pk[i], pk_n[i], call8, 'C', &v);

        CHECK_EQ(v.id, 0x1234);
        if (i == 0) {
            CHECK_EQ(k, DX_HEADER);
            CHECK(!memcmp(v.hdr + 3, "XRF012 C", 8));       /* RPT2 */
            CHECK(!memcmp(v.hdr + 11, "W1BAW  B", 8));      /* RPT1: our call, our module */
            CHECK(!memcmp(v.hdr + 19, "CQCQCQ  ", 8));      /* UR */
            CHECK(!memcmp(v.hdr + 27, "W1BAW   ", 8));      /* MY */
        } else {
            CHECK_EQ(k, DX_VOICE);
            CHECK_EQ(v.seq, (i - 1) % 21);
            CHECK(!memcmp(v.ambe, frames[i - 1], 9));
            last_n += v.last;
            CHECK_EQ(v.last, i == npk - 1);
        }
    }
    CHECK_EQ(last_n, nf ? 1 : 0);
    /* no reflector or no call: nothing at all */
    {
        static struct nt_tx t;
        struct nt_tx_ctx x;

        ctx(&x, HSN_DEXTRA);
        x.ref[0] = 0;
        npk = 0;
        nt_tx_begin(&t, &x, 1);
        nt_tx_frame(&t, frames[0], collect, 0);
        nt_tx_frame(&t, frames[1], collect, 0);
        nt_tx_end(&t, collect, 0);
        CHECK_EQ(npk, 0);
        ctx(&x, HSN_DEXTRA);
        x.call[0] = 0;
        nt_tx_begin(&t, &x, 1);
        nt_tx_frame(&t, frames[0], collect, 0);
        nt_tx_end(&t, collect, 0);
        CHECK_EQ(npk, 0);
    }
    make_frames(0);
}

int main(void)
{
    static const int sizes[] = { 0, 1, 2, NF };

    make_frames(0);
    for (int i = 0; i < 4; i++) {
        dmr(sizes[i]);
        ysf(sizes[i]);
        m17(sizes[i]);
        dstar(sizes[i]);
    }
    return check_done("test_nt_tx");
}

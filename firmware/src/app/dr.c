/* D-STAR DR mode's rules: see dr.h */
#include "dr.h"

static const char cq[] = "CQCQCQ  ", direct[] = "DIRECT  ";

/* @in (at most 8 bytes, NUL ends it early) into @out, space padded */
static void pad8(const char *in, char out[9])
{
    int i = 0;

    for (; i < DR_FIELD && in && in[i]; i++)
        out[i] = in[i];
    for (; i < DR_FIELD; i++)
        out[i] = ' ';
    out[DR_FIELD] = 0;
}

static int eq8(const char *a, const char *b)
{
    for (int i = 0; i < DR_FIELD; i++)
        if (a[i] != b[i])
            return 0;
    return 1;
}

int dr_direct(const char *rpt1)
{
    return rpt1 && eq8(rpt1, direct);
}

void dr_fields(const char *ur_saved, const char *r1_saved, const char *r2_saved, char ur[9], char rpt1[9],
               char rpt2[9])
{
    pad8(ur_saved && ur_saved[0] ? ur_saved : cq, ur);
    if (!r1_saved || !r1_saved[0] || dr_direct(r1_saved)) {
        pad8(direct, rpt1);
        pad8(direct, rpt2);
        return;
    }
    pad8(r1_saved, rpt1);
    if (r2_saved && r2_saved[0]) {
        pad8(r2_saved, rpt2);
    } else {
        pad8(r1_saved, rpt2);
        rpt2[DR_FIELD - 1] = 'G';
    }
}

static int an(int c)
{
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

static int cap(int c)
{
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

int dr_split(const char *rpt1, char call[9], int *module)
{
    int n = 0, m;

    call[0] = 0;
    if (!rpt1 || dr_direct(rpt1))
        return 0;
    for (int i = 0; i < DR_FIELD; i++)
        if (!rpt1[i])
            return 0;                   /* not a whole field */
    m = cap(rpt1[DR_FIELD - 1]);
    if (m < 'A' || m > 'Z')
        return 0;
    while (n < DR_FIELD - 1 && an(cap(rpt1[n]))) {
        call[n] = (char)cap(rpt1[n]);
        n++;
    }
    for (int i = n; i < DR_FIELD - 1; i++)
        if (rpt1[i] != ' ')
            return 0;                   /* "N0 RPT B": not a call */
    call[n] = 0;
    if (n < 3) {
        call[0] = 0;
        return 0;
    }
    *module = m;
    return 1;
}

int dr_reflector(const char *typed, char name[9], int *module)
{
    int n = 0, len = 0, m;

    name[0] = 0;
    if (!typed)
        return 0;
    while (typed[len])
        len++;
    while (len && typed[len - 1] == ' ')
        len--;
    if (len < 4)
        return 0;
    m = cap(typed[len - 1]);
    if (m < 'A' || m > 'Z')
        return 0;
    len--;
    if (typed[len - 1] == ' ')          /* "XRF012 A" */
        len--;
    if (len < 3 || len > 6)
        return 0;
    for (; n < len; n++) {
        if (!an(cap(typed[n]))) {
            name[0] = 0;
            return 0;
        }
        name[n] = (char)cap(typed[n]);
    }
    name[n] = 0;
    *module = m;
    return 1;
}

uint32_t dr_id(const char *ur_saved, const char *r1_saved, const char *r2_saved)
{
    char f[3][9];
    uint32_t h = 2166136261u;           /* FNV-1a */

    dr_fields(ur_saved, r1_saved, r2_saved, f[0], f[1], f[2]);
    for (int k = 0; k < 3; k++)
        for (int i = 0; i < DR_FIELD; i++)
            h = (h ^ (uint8_t)f[k][i]) * 16777619u;
    return h < 2 ? h + 2 : h;
}

static struct dr_access acc;

#define BARRIER() __asm__ volatile("" ::: "memory")

/* the GUI task writes, the radio task reads (dr_tx_block): not set while
 * it changes, so a half-written one is never taken */
void dr_access_set(const char *rpt1, uint32_t out_hz, int32_t offset_hz)
{
    acc.set = 0;
    BARRIER();
    pad8(rpt1, acc.rpt1);
    acc.out_hz = out_hz;
    acc.offset_hz = offset_hz;
    BARRIER();
    acc.set = 1;
}

void dr_access_clear(void)
{
    acc.set = 0;
}

void dr_access_get(struct dr_access *a)
{
    *a = acc;
}

void dr_access_put(const struct dr_access *a)
{
    if (a->set)
        dr_access_set(a->rpt1, a->out_hz, a->offset_hz);
    else
        dr_access_clear();
}

static volatile uint8_t dup_open = DR_DUP_TX_BENCHED;

int dr_dup_locked(void)
{
    return !dup_open;
}

int dr_dup_unlock(int on, int allowed)
{
    if (on && !allowed)
        return -1;
    dup_open = on != 0;
    return 0;
}

int dr_tx_block(const char *rpt1, uint32_t hz, uint32_t tx_hz)
{
    char r[9];

    pad8(rpt1, r);
    if (!rpt1 || !rpt1[0] || dr_direct(r))
        return DR_TX_OK;                /* simplex: no route to check */
    if (!acc.set || !eq8(r, acc.rpt1))
        return DR_TX_NOT_CHOSEN;
    if (acc.offset_hz && dr_dup_locked())
        return DR_TX_DUPLEX;
    if (hz != acc.out_hz)
        return DR_TX_OFF_FREQ;
    if (tx_hz != acc.out_hz + (uint32_t)acc.offset_hz)
        return DR_TX_SHIFT;
    return DR_TX_OK;
}

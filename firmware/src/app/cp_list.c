/* The code plug's lists for the CODE PLUG page: see cp_list.h */
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "cp_card.h"
#include "cp_list.h"
#include "radio.h"

static volatile int cpl_state = CPL_IDLE;
static volatile uint32_t cpl_seq;           /* counts the questions: an answer to an older one is dropped */
static struct cp_ask cpl_q;               /* the question: the GUI task's until CPL_BUSY */
static struct cp_list cpl_a;           /* the remote task's until CPL_DONE */
static struct sbx_cp_channel cpl_ch;

/* the remote task's working copies (not on its stack) */
static struct sbx_cp_person cpl_people[CP_LIST_ROWS + 1];
static struct sbx_cp_near cpl_near[CP_LIST_NEAR_MAX];

const char *cp_list_mode_name(int mode)
{
    static const char *const names[] = {
        [RADIO_LSB] = "LSB", [RADIO_USB] = "USB", [RADIO_CW] = "CW", [RADIO_CWR] = "CW-R",
        [RADIO_RTTY] = "RTTY", [RADIO_AM] = "AM", [RADIO_FM] = "FM", [RADIO_WFM] = "WFM",
        [RADIO_DV] = "DV", [RADIO_DMR] = "DMR", [RADIO_YSF] = "YSF", [RADIO_P25] = "P25",
        [RADIO_M17] = "M17", [RADIO_NXDN48] = "NXDN-N", [RADIO_NXDN96] = "NXDN", [RADIO_FDV] = "FreeDV",
    };

    return mode >= 0 && mode < (int)(sizeof names / sizeof names[0]) && names[mode] ? names[mode] : "?";
}

/* @hz as MHz with 4 decimals: "146.9400" */
static int cpl_mhz(char *out, int size, uint32_t hz)
{
    return format(out, size, "%lu.%04lu", (unsigned long)(hz / 1000000), (unsigned long)(hz % 1000000 / 100));
}

void cp_list_channel_text(const struct sbx_cp_channel *c, char *out, int size)
{
    char f[16], s[24] = "";

    cpl_mhz(f, sizeof f, c->rx_hz);
    if ((c->flags & SBX_CP_FLAG_TX_OFF) || !c->tx_hz) {
        format(s, sizeof s, "RX only");
    } else if (c->tx_hz != c->rx_hz) {
        uint32_t d = c->tx_hz > c->rx_hz ? c->tx_hz - c->rx_hz : c->rx_hz - c->tx_hz;

        if (d <= 10000000u)             /* a repeater's shift: 10 MHz at the most (70 cm's) */
            format(s, sizeof s, "%c%lu.%03lu", c->tx_hz > c->rx_hz ? '+' : '-', (unsigned long)(d / 1000000),
                   (unsigned long)(d % 1000000 / 1000));
        else {
            char t[16];

            cpl_mhz(t, sizeof t, c->tx_hz);
            format(s, sizeof s, "split %s", t);
        }
    }
    format(out, size, "%3u %16s %8s %6s %s", c->ch, c->name, f, cp_list_mode_name(c->mode), s);
    /* cut the blanks the widths left at the end */
    for (int n = (int)strlen(out); n > 0 && out[n - 1] == ' '; n--)
        out[n - 1] = 0;
}

/* ---- the GUI task */

int cp_list_ask(const struct cp_ask *a)
{
    if (!a || a->kind >= CPL_KINDS)
        return -1;
    taskENTER_CRITICAL();
    if (cpl_state == CPL_BUSY) {
        taskEXIT_CRITICAL();
        return -1;
    }
    cpl_q = *a;
    cpl_q.text[CP_LIST_PREFIX - 1] = 0;
    cpl_seq++;
    cpl_state = CPL_BUSY;
    taskEXIT_CRITICAL();
    return 0;
}

int cp_list_state(void)
{
    return cpl_state;
}

int cp_list_take(struct cp_list *out)
{
    if (cpl_state != CPL_DONE || cpl_q.kind == CPL_CHANNEL)
        return -1;
    __asm__ volatile("" ::: "memory");
    *out = cpl_a;
    cpl_state = CPL_IDLE;
    return 0;
}

int cp_list_take_channel(struct sbx_cp_channel *out)
{
    if (cpl_state != CPL_DONE || cpl_q.kind != CPL_CHANNEL)
        return -1;
    __asm__ volatile("" ::: "memory");
    *out = cpl_ch;
    cpl_state = CPL_IDLE;
    return 0;
}

void cp_list_cancel(void)
{
    /* a question under way: the remote task's answer is dropped at its
     * turn (it sees CPL_IDLE); none: nothing to do */
    cpl_state = CPL_IDLE;
}

/* ---- the remote task */

static void cpl_add(struct cp_list *l, int what, uint16_t ch, const char *text)
{
    struct cp_row *r = &l->row[l->n++];

    r->what = (uint8_t)what;
    r->ch = ch;
    format(r->text, sizeof r->text, "%s", text);
}

/* channel number @ch as a row of @l (one not there: as its number) */
static void cpl_add_ch(void *rd, struct cp_list *l, int ch, const char *before)
{
    struct sbx_cp_channel c;
    char t[CP_LIST_TEXT], row[CP_LIST_TEXT];

    if (ch < 0 || sbx_cp_channel(rd, (uint16_t)ch, &c) != 1) {
        format(t, sizeof t, "%3d ?", ch);
        ch = ch < 0 ? 0 : ch;
    } else {
        cp_list_channel_text(&c, t, sizeof t);
    }
    format(row, sizeof row, "%s%s", before ? before : "", t);
    cpl_add(l, CPR_CHANNEL, (uint16_t)ch, row);
}

/* the rows of @l are @skip.. of a list of @total */
static void cpl_page(struct cp_list *l, uint32_t total)
{
    l->total = total;
    l->more = l->skip + (uint32_t)l->n < total;
}

static int cpl_zones(void *rd, struct cp_list *l)
{
    /* row 0 of the list is "all channels", then the zones */
    uint32_t nz = sbx_cp_count(rd, SBX_CP_S_ZONES), total = nz + 1;

    for (uint32_t k = l->skip; k < total && l->n < CP_LIST_ROWS; k++) {
        struct sbx_cp_zone z;
        char t[CP_LIST_TEXT];

        if (k == 0) {
            format(t, sizeof t, "* (%lu)", (unsigned long)sbx_cp_count(rd, SBX_CP_S_CHANNELS));
            cpl_add(l, CPR_ALL, 0, t);
            continue;
        }
        if (sbx_cp_zone(rd, k - 1, &z) != 1)
            return -1;
        format(t, sizeof t, "%s (%u)", z.name, z.n);
        cpl_add(l, CPR_ZONE, (uint16_t)(k - 1), t);
    }
    cpl_page(l, total);
    return 0;
}

static int cpl_zone(void *rd, struct cp_list *l, uint32_t i)
{
    struct sbx_cp_zone z;

    if (sbx_cp_zone(rd, i, &z) != 1)
        return -1;
    format(l->title, sizeof l->title, "%s", z.name);
    for (uint32_t k = l->skip; k < z.n && l->n < CP_LIST_ROWS; k++)
        cpl_add_ch(rd, l, sbx_cp_zone_channel(rd, &z, (uint16_t)k), 0);
    cpl_page(l, z.n);
    return 0;
}

static int cpl_all(void *rd, struct cp_list *l)
{
    uint32_t total = sbx_cp_count(rd, SBX_CP_S_CHANNELS);

    for (uint32_t k = l->skip; k < total && l->n < CP_LIST_ROWS; k++) {
        struct sbx_cp_channel c;
        char t[CP_LIST_TEXT];

        if (sbx_cp_channel_at(rd, k, &c) != 1)
            return -1;
        cp_list_channel_text(&c, t, sizeof t);
        cpl_add(l, CPR_CHANNEL, c.ch, t);
    }
    cpl_page(l, total);
    return 0;
}

static int cpl_site(void *rd, struct cp_list *l, const char *call)
{
    struct sbx_cp_site s;
    int r = sbx_cp_site(rd, call, &s);

    if (r < 0)
        return -1;
    format(l->title, sizeof l->title, "%s", call);
    if (r == 0) {
        cpl_page(l, 0);
        return 0;
    }
    format(l->title, sizeof l->title, "%s", s.call);
    for (uint32_t k = l->skip; k < s.n && l->n < CP_LIST_ROWS; k++)
        cpl_add_ch(rd, l, sbx_cp_site_channel(rd, &s, (uint16_t)k), 0);
    cpl_page(l, s.n);
    return 0;
}

static int cpl_calls(void *rd, struct cp_list *l, const char *prefix)
{
    int n = sbx_cp_people_by_call(rd, prefix, l->skip, cpl_people, CP_LIST_ROWS + 1);

    if (n < 0)
        return -1;
    format(l->title, sizeof l->title, "%s", prefix);
    for (int k = 0; k < n && l->n < CP_LIST_ROWS; k++) {
        const struct sbx_cp_person *p = &cpl_people[k];
        char t[CP_LIST_TEXT], id[16] = "";

        if (p->n_dmr)
            format(id, sizeof id, "%lu", (unsigned long)p->dmr1);
        else if (p->nxdn)
            format(id, sizeof id, "NXDN %lu", (unsigned long)p->nxdn);
        else if (p->p25)
            format(id, sizeof id, "P25 %lu", (unsigned long)p->p25);
        format(t, sizeof t, "%10s %s%s%s%s%s", p->call, id, p->name[0] ? "  " : "", p->name,
               p->city[0] ? ", " : "", p->city);
        cpl_add(l, CPR_PERSON, 0, t);
    }
    l->total = 0;                       /* not counted: MORE while there are more */
    l->more = n > CP_LIST_ROWS;
    return 0;
}

static int cpl_nearest(void *rd, struct cp_list *l, int32_t lat, int32_t lon)
{
    int n = 0;

    /* the squares around first; further only when nothing is that near */
    for (int ring = 1; ring <= 3 && n == 0; ring += 2)
        if ((n = sbx_cp_near(rd, lat, lon, ring, cpl_near, CP_LIST_NEAR_MAX)) < 0)
            return -1;
    for (uint32_t k = l->skip; k < (uint32_t)n && l->n < CP_LIST_ROWS; k++) {
        char km[16];

        format(km, sizeof km, "%4lu km ", (unsigned long)cpl_near[k].km);
        cpl_add_ch(rd, l, cpl_near[k].ch, km);
    }
    cpl_page(l, (uint32_t)n);
    return 0;
}

static struct sbx_cp_channel one_ch;    /* the remote task's until one_state is not CPL_BUSY */
static volatile uint16_t one_want;
static volatile int one_state = CPL_IDLE;

int cp_list_one(uint16_t ch, struct sbx_cp_channel *out)
{
    int s = one_state;

    if (s == CPL_IDLE || (s != CPL_BUSY && one_want != ch)) {
        one_want = ch;
        one_state = s = CPL_BUSY;
    }
    if (s != CPL_BUSY) {
        if (s == CPL_DONE)
            *out = one_ch;
        one_state = CPL_IDLE;
    }
    return s;
}

void cp_list_one_cancel(void)
{
    one_state = CPL_IDLE;
}

static void one_poll(void)
{
    int st = cp_card_state(), r = CPL_NOPLUG;
    uint16_t want = one_want;
    void *rd;

    if (one_state != CPL_BUSY || st == CPC_CHECKING)
        return;
    if (st == CPC_READY && (rd = cp_card_reader()) != 0)
        r = sbx_cp_channel(rd, want, &one_ch) == 1 ? CPL_DONE : CPL_FAULT;
    taskENTER_CRITICAL();
    if (one_state == CPL_BUSY && one_want == want)      /* not let go, nor another asked for, meanwhile */
        one_state = r;
    taskEXIT_CRITICAL();
}

void cp_list_poll(void)
{
    struct cp_ask a;
    uint32_t s;
    void *rd;
    int r;

    one_poll();
    taskENTER_CRITICAL();
    if (cpl_state != CPL_BUSY) {
        taskEXIT_CRITICAL();
        return;
    }
    a = cpl_q;
    s = cpl_seq;
    taskEXIT_CRITICAL();
    if (!(rd = cp_card_reader())) {
        taskENTER_CRITICAL();
        if (cpl_state == CPL_BUSY && cpl_seq == s)
            cpl_state = CPL_NOPLUG;
        taskEXIT_CRITICAL();
        return;
    }
    memset(&cpl_a, 0, sizeof cpl_a);
    cpl_a.kind = a.kind;
    cpl_a.skip = a.skip;
    switch (a.kind) {
    case CPL_ZONES:   r = cpl_zones(rd, &cpl_a); break;
    case CPL_ZONE:    r = cpl_zone(rd, &cpl_a, a.index); break;
    case CPL_ALL:     r = cpl_all(rd, &cpl_a); break;
    case CPL_SITE:    r = cpl_site(rd, &cpl_a, a.text); break;
    case CPL_CALLS:   r = cpl_calls(rd, &cpl_a, a.text); break;
    case CPL_NEAR:    r = cpl_nearest(rd, &cpl_a, a.lat_e6, a.lon_e6); break;
    default:          r = sbx_cp_channel(rd, (uint16_t)a.index, &cpl_ch) == 1 ? 0 : -1; break;
    }
    taskENTER_CRITICAL();
    if (cpl_state == CPL_BUSY && cpl_seq == s)  /* not let go (cp_list_cancel) or asked again meanwhile */
        cpl_state = r ? CPL_FAULT : CPL_DONE;
    taskEXIT_CRITICAL();
}

/* PACKET's monitor model: see packet_mon.h. */
#include "packet_mon.h"
#include "lib.h"

static char upper(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

/* @hay contains @needle, case ignored. Empty @needle always matches. */
static int has_ci(const char *hay, const char *needle)
{
    if (!needle[0])
        return 1;
    for (int i = 0; hay[i]; i++) {
        int j = 0;
        while (needle[j] && upper(hay[i + j]) == upper(needle[j]))
            j++;
        if (!needle[j])
            return 1;
        if (!hay[i + j])
            break;
    }
    return 0;
}

/* Copy @s to @dst (@cap bytes, NUL-ended). */
static void copy(char *dst, const char *s, int cap)
{
    int i = 0;
    if (cap <= 0)
        return;
    for (; i < cap - 1 && s[i]; i++)
        dst[i] = s[i];
    dst[i] = 0;
}

int pkt_tnc2_ends(const char *tnc2, char *src, char *dst, int cap)
{
    int i = 0, j;

    if (cap > 0) {
        src[0] = 0;
        dst[0] = 0;
    }
    if (!tnc2)
        return 0;
    /* SRC up to '>' */
    for (; tnc2[i] && tnc2[i] != '>'; i++) {
        if (i < cap - 1)
            src[i] = tnc2[i];
    }
    if (tnc2[i] != '>' || i == 0) {
        if (cap > 0)
            src[0] = 0;
        return 0;
    }
    if (cap > 0)
        src[i < cap ? i : cap - 1] = 0;
    i++; /* past '>' */
    /* DST up to ',' or ':' */
    for (j = 0; tnc2[i] && tnc2[i] != ',' && tnc2[i] != ':'; i++, j++) {
        if (j < cap - 1)
            dst[j] = tnc2[i];
    }
    if (cap > 0)
        dst[j < cap ? j : cap - 1] = 0;
    return (src[0] && dst[0]) ? 1 : 0;
}

void pkt_mon_clear(struct pkt_mon *m)
{
    memset(m, 0, sizeof *m);
    m->seq = 1;
}

static int same_pair(const struct pkt_sess *s, const char *a, const char *b)
{
    return (!strcmp(s->a, a) && !strcmp(s->b, b)) || (!strcmp(s->a, b) && !strcmp(s->b, a));
}

/* The session for the pair {a,b}, making or reusing a slot. 0 if none free
 * and none could be reused. */
static struct pkt_sess *sess_for(struct pkt_mon *m, const char *a, const char *b)
{
    struct pkt_sess *free_slot = 0, *oldest = 0;

    for (int i = 0; i < PKT_SESS; i++) {
        struct pkt_sess *s = &m->sess[i];
        if (s->used && same_pair(s, a, b))
            return s;
        if (!s->used) {
            if (!free_slot)
                free_slot = s;
        } else if (!oldest || (int32_t)(s->last_ms - oldest->last_ms) < 0) {
            oldest = s;
        }
    }
    if (free_slot) {
        memset(free_slot, 0, sizeof *free_slot);
        free_slot->used = 1;
        copy(free_slot->a, a, PKT_CALL);
        copy(free_slot->b, b, PKT_CALL);
        return free_slot;
    }
    /* reuse the least-recently-heard slot */
    if (oldest) {
        memset(oldest, 0, sizeof *oldest);
        oldest->used = 1;
        copy(oldest->a, a, PKT_CALL);
        copy(oldest->b, b, PKT_CALL);
        return oldest;
    }
    return 0;
}

static void track(struct pkt_mon *m, uint8_t ftype, const char *tnc2, uint32_t now_ms)
{
    char src[PKT_CALL], dst[PKT_CALL];
    struct pkt_sess *s;

    if (ftype == PKT_FT_UI || ftype == PKT_FT_NONE)
        return; /* unconnected traffic is not a link */
    if (!pkt_tnc2_ends(tnc2, src, dst, PKT_CALL))
        return;
    s = sess_for(m, src, dst);
    if (!s)
        return;
    s->last_ms = now_ms;
    if (s->frames < 0xFFFF)
        s->frames++;
    switch (ftype) {
    case PKT_FT_SABM:
    case PKT_FT_SABME:
        /* the caller is @src: keep it as end a */
        copy(s->a, src, PKT_CALL);
        copy(s->b, dst, PKT_CALL);
        s->state = PKT_S_LINKING;
        break;
    case PKT_FT_UA:
        s->state = (s->state == PKT_S_CLOSING) ? PKT_S_DOWN : PKT_S_UP;
        break;
    case PKT_FT_DISC:
        s->state = PKT_S_CLOSING;
        break;
    case PKT_FT_DM:
        s->state = PKT_S_DOWN;
        break;
    default:
        if (s->state == PKT_S_NONE)
            s->state = PKT_S_UP; /* data heard mid-link */
        break;
    }
}

void pkt_mon_add(struct pkt_mon *m, uint8_t kind, uint8_t ftype, uint16_t corrected,
                 const char *tnc2, uint32_t now_ms)
{
    int slot = (m->head + m->n) % PKT_LINES;
    struct pkt_line *ln;

    if (!tnc2)
        return;
    if (m->n == PKT_LINES) {
        m->head = (m->head + 1) % PKT_LINES;
        slot = (m->head + m->n - 1) % PKT_LINES;
    } else {
        m->n++;
    }
    ln = &m->line[slot];
    ln->kind = kind;
    ln->ftype = ftype;
    ln->corrected = corrected;
    copy(ln->text, tnc2, PKT_TEXT);
    m->total++;
    m->seq++;
    track(m, ftype, tnc2, now_ms);
}

int pkt_mon_count(const struct pkt_mon *m)
{
    int c = 0;
    for (int i = 0; i < m->n; i++) {
        int idx = (m->head + i) % PKT_LINES;
        if (has_ci(m->line[idx].text, m->filter))
            c++;
    }
    return c;
}

const struct pkt_line *pkt_mon_get(const struct pkt_mon *m, int i)
{
    int seen = 0;
    if (i < 0)
        return 0;
    /* newest first */
    for (int k = m->n - 1; k >= 0; k--) {
        int idx = (m->head + k) % PKT_LINES;
        if (!has_ci(m->line[idx].text, m->filter))
            continue;
        if (seen == i)
            return &m->line[idx];
        seen++;
    }
    return 0;
}

void pkt_mon_set_filter(struct pkt_mon *m, const char *f)
{
    int i = 0;
    if (f)
        for (; i < PKT_CALL - 1 && f[i]; i++)
            m->filter[i] = upper(f[i]);
    m->filter[i] = 0;
    m->seq++;
}

int pkt_mon_sess_count(const struct pkt_mon *m)
{
    int c = 0;
    for (int i = 0; i < PKT_SESS; i++)
        if (m->sess[i].used)
            c++;
    return c;
}

const struct pkt_sess *pkt_mon_sess_get(const struct pkt_mon *m, int i)
{
    int order[PKT_SESS], n = 0;

    if (i < 0)
        return 0;
    for (int k = 0; k < PKT_SESS; k++)
        if (m->sess[k].used)
            order[n++] = k;
    /* insertion sort, most-recently-heard first (stable: earlier slot wins a tie) */
    for (int a = 1; a < n; a++) {
        int key = order[a], b = a - 1;
        while (b >= 0 && (int32_t)(m->sess[order[b]].last_ms - m->sess[key].last_ms) < 0) {
            order[b + 1] = order[b];
            b--;
        }
        order[b + 1] = key;
    }
    return (i < n) ? &m->sess[order[i]] : 0;
}

void pkt_mon_age(struct pkt_mon *m, uint32_t now_ms)
{
    for (int i = 0; i < PKT_SESS; i++) {
        struct pkt_sess *s = &m->sess[i];
        if (s->used && (uint32_t)(now_ms - s->last_ms) > PKT_SESS_IDLE_MS) {
            memset(s, 0, sizeof *s);
            m->seq++;
        }
    }
}

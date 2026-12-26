/* Resolving the one logbook's revisions for a counting reader. See
 * log_merge.h. Pure logic: an open-addressing table of id -> winning
 * revision over the lent bytes, keyed by the id (ids rise from 1, so 0 is
 * the empty slot). Byte-wise field access, so the lent buffer needs no
 * alignment. */

#include "log_merge.h"

/* entry layout within a 12-byte slot: id(4 LE) rev(4 LE) del(1) taken(1) */
static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void wr32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint8_t *slot(const struct log_merge *m, uint32_t i)
{
    return m->slots + (uint32_t)i * LM_ENTRY;
}

uint32_t lm_cap(uint32_t bytes)
{
    return bytes / LM_ENTRY;
}

void lm_reset(struct log_merge *m, uint8_t *mem, uint32_t bytes)
{
    uint32_t i;

    m->slots = mem;
    m->cap = lm_cap(bytes);
    m->n = 0;
    m->overflow = 0;
    for (i = 0; i < m->cap * LM_ENTRY; i++)
        mem[i] = 0;
}

/* The slot holding @id, or -1 if it is not in the table. */
static int32_t find(const struct log_merge *m, uint32_t id)
{
    uint32_t h, i;

    if (m->cap == 0)
        return -1;
    h = id % m->cap;
    for (i = 0; i < m->cap; i++) {
        uint8_t *e = slot(m, (h + i) % m->cap);
        uint32_t sid = rd32(e);
        if (sid == 0)
            return -1;                  /* an empty slot: not present */
        if (sid == id)
            return (int32_t)((h + i) % m->cap);
    }
    return -1;
}

void lm_note(struct log_merge *m, uint32_t id, uint32_t rev, int deleted)
{
    uint32_t h, i;

    if (id == 0)
        return;                         /* unnumbered: never tracked */
    if (m->cap == 0) {
        m->overflow = 1;
        return;
    }
    h = id % m->cap;
    for (i = 0; i < m->cap; i++) {
        uint8_t *e = slot(m, (h + i) % m->cap);
        uint32_t sid = rd32(e);
        if (sid == id) {
            uint32_t best = rd32(e + 4);
            if (rev > best) {
                wr32(e + 4, rev);
                e[8] = deleted ? 1 : 0;
            } else if (rev == best && deleted) {
                e[8] = 1;               /* a deletion wins at an equal rev */
            }
            return;
        }
        if (sid == 0) {                 /* a free slot: this id is new */
            wr32(e, id);
            wr32(e + 4, rev);
            e[8] = deleted ? 1 : 0;
            e[9] = 0;                   /* not taken */
            m->n++;
            return;
        }
    }
    m->overflow = 1;                    /* the table is full: this id is uncounted */
}

int lm_keep(struct log_merge *m, uint32_t id, uint32_t rev, int deleted)
{
    int32_t s;
    uint8_t *e;

    if (id == 0)
        return deleted ? 0 : 1;         /* every unnumbered non-deletion counts */
    s = find(m, id);
    if (s < 0)
        return 0;                       /* never noted, or overflowed */
    e = slot(m, (uint32_t)s);
    if (rev != rd32(e + 4))
        return 0;                       /* not the winning revision */
    if (e[8])
        return 0;                       /* the winner is a deletion */
    if (e[9])
        return 0;                       /* this contact was already taken */
    e[9] = 1;
    return 1;
}

int lm_seen(const struct log_merge *m, uint32_t id)
{
    if (id == 0)
        return 0;
    return find(m, id) >= 0;
}

int lm_overflow(const struct log_merge *m)
{
    return m->overflow;
}

uint32_t lm_ids(const struct log_merge *m)
{
    return m->n;
}

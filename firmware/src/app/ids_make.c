/* IDS.BIN made on the radio: see ids_make.h; the file's layout: ids.c */
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "heap_room.h"
#include "ids.h"
#include "ids_csv.h"
#include "ids_make.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "sd_paths.h"

#undef LOG_TAG
#define LOG_TAG "ids"

#ifndef TICKS_PER_MS
#define TICKS_PER_MS 6000u              /* board/rza1.h; the host tests have no board */
#endif
#define TURN       (5 * TICKS_PER_MS)   /* a turn's work; a cluster being written ends it late */
#define BLOCK      4096u
#define BLOCK_BITS ((BLOCK - 4) * 8)
#define HEAD       4096u                /* the file before the database: the header, zeros */
#define CHUNK      16u                  /* a list's entries from each 16th */
#define NONE       0xFFFFFFFFu

#define BLOCKS     2048u                /* 8 MB of records */
#define COUNTRIES  254u
#define STATES     3072u
#define STATE_TEXT (28u * 1024)
#define STATE_HASH 4096u
#define NAMES      65536u               /* past it a name is in its record */
#define PLACES     196608u
#define OTHERS     4096u                /* places in another country than their ID's first three digits say, and NONE */
#define NAME_SETS  1024u
#define PLACE_SETS 1024u
#define MAP_MAX    4096u                /* ids.c: a file of more clusters is not read */

enum { F_DELTA, F_CALL, F_NAME, F_PLACE, F_OTHER, FIELDS };
/* a number is a class (2 bits), then that many bits, counted on from the
 * class before */
static const uint8_t WIDTH[FIELDS][4] = {
    { 1, 4, 8, 24 },                    /* from the ID before: most are 1 */
    { 1, 8, 12, 16 },                   /* always 1: the whole call follows */
    { 6, 10, 13, 17 },
    { 1, 13, 16, 18 },
    { 3, 6, 9, 12 },
};

struct slot { uint32_t tag, no; };      /* what was seen: 46 bits of its hash, its number (18 bits) */

struct tables {                         /* made in the first reading, used in the others */
    uint32_t first[BLOCKS];             /* each block's first ID */
    uint16_t name_len[NAMES / CHUNK], place_len[PLACES / CHUNK];        /* bytes of each 16 entries */
    uint32_t other[OTHERS];
    uint16_t state_at[STATES], state_hash[STATE_HASH];
    uint8_t state[STATE_TEXT];          /* the list's entries as they are in the file */
    char country[COUNTRIES][32];
    uint8_t prefix[1000];               /* an ID's first three digits: its country */
    /* this reading's */
    struct slot seen_name[NAME_SETS][2], seen_place[PLACE_SETS][2];
    uint8_t place[48];                  /* the place list's entry before */
    int place_n;
    uint8_t block[BLOCK] __attribute__((aligned(4)));
};

#define WAYS      16
#define WAY_BUF   4096
#define LINE_MAX  400                   /* a record as a line, every letter of it a quote */
#define RUNS      1024
#define RUN_LINES 2048
struct way {
    struct fat_reader rd;
    uint32_t base, end;                 /* the file's offset of buf[0], the run's end */
    int n, pos, len;                    /* len 0: the run is done */
    uint32_t id;
    char line[LINE_MAX];
    uint8_t buf[WAY_BUF] __attribute__((aligned(4)));
};
struct sorter {
    uint32_t run[RUNS + 1];             /* where each run starts in the file, and the last one's end */
    int runs, done, out;                /* runs in it; merged of them; runs written of the next file */
    int level;                          /* merges done */
    int n, k, used;
    union {
        struct {
            struct { uint32_t id, at; } line[RUN_LINES];
            char text[96 * 1024];
        } r;
        struct way w[WAYS];
    } u;
};

enum { S_CHECK, S_RUNS, S_RUN_OUT, S_MERGE_IN, S_MERGE, S_BLOCKS, S_NAMES, S_PLACES, S_VERIFY };

struct job {
    int step, sorting, sorted, merges;  /* merges: the levels there will be */
    uint32_t dir;                       /* where IDS.BIN goes */
    uint32_t stamp;                     /* the list's date */
    /* the list read */
    uint32_t cluster, size, at, sum, sum1;
    struct fat_reader rd;
    int n, pos, ended;
    struct ids_csv csv;
    uint8_t buf[BLOCK] __attribute__((aligned(4)));
    /* the records */
    uint32_t last, records, skipped, unplaced, blocks, lost;
    uint32_t names, places, others, nowhere, countries, states;     /* nowhere: 1 with NONE in others */
    int state_used;
    uint32_t name_bytes, place_bytes;
    int bit, in_block;
    uint32_t db_size, place_list;
    uint32_t records1, names1, places1, others1, countries1, states1, blocks1;
    /* the file written */
    struct fat_stream out;
    uint8_t *chunk;
    uint32_t chunk_size, chunk_n, out_size, out_crc;
    int out_error;
    union {
        struct tables t;
        struct sorter s;
    } m;
};

static struct job *J;
static volatile int want, stop;
static struct ids_make_status st;
static int mended;

/* ---- asked and told, between the tasks ---- */

void ids_make_start(void)
{
    taskENTER_CRITICAL();
    if (st.state != IDM_BUSY) {
        memset(&st, 0, sizeof st);
        st.state = IDM_BUSY;
        stop = 0;
        want = 1;
    }
    taskEXIT_CRITICAL();
}

void ids_make_stop(void)
{
    taskENTER_CRITICAL();
    if (st.state == IDM_BUSY)
        stop = 1;
    taskEXIT_CRITICAL();
}

void ids_make_get(struct ids_make_status *s)
{
    taskENTER_CRITICAL();
    *s = st;
    taskEXIT_CRITICAL();
}

static void progress(struct job *j, uint32_t at, uint32_t of)
{
    /* the readings of the list, each as long as another, and the new file's */
    int all = 5 + (j->sorted ? 1 + j->merges : 0), now;
    int pass = j->step == S_RUNS || j->step == S_RUN_OUT ? 0 : j->step == S_MERGE || j->step == S_MERGE_IN ? 1 + j->m.s.level :
               (j->sorted ? 1 + j->merges : 0) +
               (j->step == S_CHECK ? 0 : j->step == S_BLOCKS ? 1 : j->step == S_NAMES ? 2 : j->step == S_PLACES ? 3 : 4);

    now = (int)((uint32_t)pass * 100 / (uint32_t)all + (of ? at / (of / 100 + 1) : 0) / (uint32_t)all);
    if (now > 99)
        now = 99;
    taskENTER_CRITICAL();
    if (now > st.pct)
        st.pct = now;
    st.records = j->records1 ? j->records1 : j->records;
    st.skipped = j->skipped;
    st.unplaced = j->unplaced;
    st.sorted = j->sorted;
    taskEXIT_CRITICAL();
}

static int why_of(int e)
{
    return e == E_FULL || e == E_DIRFULL ? IDW_FULL : e == E_NOCARD ? IDW_NOCARD : IDW_CARD;
}

/* ---- the new file, a cluster at a time ---- */

static void out_begin(struct job *j)
{
    memset(&j->out, 0, sizeof j->out);
    j->chunk_n = j->out_size = j->out_crc = 0;
    j->out_error = 0;
}

static void put(struct job *j, const void *data, uint32_t n)
{
    const uint8_t *d = data;

    while (n && !j->out_error) {
        uint32_t k = j->chunk_size - j->chunk_n;

        if (k > n)
            k = n;
        memcpy(j->chunk + j->chunk_n, d, k);
        j->chunk_n += k;
        j->out_size += k;
        d += k;
        n -= k;
        if (j->chunk_n == j->chunk_size) {
            j->out_crc = crc32_more(j->out_crc, j->chunk, j->chunk_n);
            j->out_error = fat_stream_add(&j->out, j->chunk, j->chunk_n);       /* (cancelled if it failed) */
            j->chunk_n = 0;
        }
    }
}

static void put32(struct job *j, uint32_t v)
{
    uint8_t b[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };

    put(j, b, 4);
}

static int out_end(struct job *j, const char *name)
{
    if (!j->out_error && j->chunk_n) {
        j->out_crc = crc32_more(j->out_crc, j->chunk, j->chunk_n);
        j->out_error = fat_stream_add(&j->out, j->chunk, j->chunk_n);
        j->chunk_n = 0;
    }
    if (!j->out_error)
        j->out_error = fat_done(fat_stream_end(&j->out, j->dir, name, (uint16_t)(j->stamp >> 16), (uint16_t)j->stamp));
    return j->out_error;
}

/* ---- the list, a record at a time ---- */

static void in_begin(struct job *j)
{
    fat_reader_open(&j->rd, j->cluster, j->size);
    ids_csv_begin(&j->csv);
    j->at = j->sum = 0;
    j->n = j->pos = j->ended = 0;
}

enum { IN_REC = 1, IN_MORE, IN_END };   /* a record; none yet, look at the clock; no more */

static int in_next(struct job *j)
{
    int r;

    while (j->pos < j->n)
        if ((r = ids_csv_byte(&j->csv, j->buf[j->pos++])))
            return r > 0 ? IN_REC : -IDW_COLUMNS;
    if (j->at < j->size) {
        uint32_t n = j->size - j->at < sizeof j->buf ? j->size - j->at : sizeof j->buf;

        if ((r = fat_read_at(&j->rd, j->at, j->buf, n)))
            return -why_of(r);
        for (uint32_t i = n; i & 3; i++)
            j->buf[i] = 0;
        for (uint32_t i = 0; i < n; i += 4) {
            uint32_t w;

            memcpy(&w, j->buf + i, 4);
            j->sum = j->sum * 31 + w;
        }
        j->at += n;
        j->n = (int)n;
        j->pos = 0;
        return IN_MORE;
    }
    if (j->ended)
        return IN_END;
    j->ended = 1;
    r = ids_csv_end(&j->csv);
    return r > 0 ? IN_REC : r < 0 ? -IDW_COLUMNS : IN_END;
}

/* ---- what is stored once ---- */

/* @text's number in a list whose entries seen lately are in @sets: the one
 * it has, or *@count (added, *@added 1); NONE if the list is full */
static uint32_t seen(struct slot (*sets)[2], uint32_t n_sets, const uint8_t *text, int n, uint32_t *count,
                     uint32_t max, int *added)
{
    uint32_t a = 2166136261u, b = 0x9E3779B9u, high, no;
    struct slot *s, first;

    for (int i = 0; i < n; i++) {
        a = (a ^ text[i]) * 16777619u;
        b = (b ^ text[i]) * 0x5BD1E995u;
        b ^= b >> 15;
    }
    a ^= a >> 13;
    high = a & ~0x3FFFFu;
    s = sets[a % n_sets];               /* (the low bits: the high ones are in the slot) */
    *added = 0;
    for (int i = 0; i < 2; i++)
        if (s[i].no && s[i].tag == b && ((s[i].no - 1) & ~0x3FFFFu) == high) {
            no = (s[i].no - 1) & 0x3FFFF;
            first = s[i];
            s[i] = s[0];
            s[0] = first;
            return no;
        }
    if (*count >= max)
        return NONE;
    no = (*count)++;
    s[1] = s[0];
    s[0].tag = b;
    s[0].no = (high | no) + 1;
    *added = 1;
    return no;
}

static uint32_t country_no(struct job *j, const char *name)
{
    struct tables *t = &j->m.t;

    for (uint32_t i = 0; i < j->countries; i++)
        if (!strcmp(t->country[i], name))
            return i;
    if (j->countries == COUNTRIES)
        return NONE;
    format(t->country[j->countries], sizeof t->country[0], "%s", name);
    return j->countries++;
}

static uint32_t state_no(struct job *j, const char *name)
{
    struct tables *t = &j->m.t;
    uint32_t h = 2166136261u, n = strlen(name), i;

    for (i = 0; i < n; i++)
        h = (h ^ (uint8_t)name[i]) * 16777619u;
    h ^= h >> 15;
    for (i = h % STATE_HASH; t->state_hash[i]; i = (i + 1) % STATE_HASH) {
        const uint8_t *e = t->state + t->state_at[t->state_hash[i] - 1];

        if (e[1] == n && !memcmp(e + 2, name, n))
            return t->state_hash[i] - 1u;
    }
    if (j->states == STATES || (uint32_t)j->state_used + 2 + n > STATE_TEXT)
        return NONE;
    t->state_at[j->states] = (uint16_t)j->state_used;
    t->state[j->state_used] = 0;
    t->state[j->state_used + 1] = (uint8_t)n;
    memcpy(t->state + j->state_used + 2, name, n);
    j->state_used += 2 + (int)n;
    t->state_hash[i] = (uint16_t)++j->states;
    return j->states - 1;
}

/* the first name's number + 1, 0: it goes in the record */
static uint32_t name_of(struct job *j, const struct ids_rec *r)
{
    struct tables *t = &j->m.t;
    uint8_t head[2] = { 0, (uint8_t)strlen(r->name) };
    uint32_t no;
    int added;

    no = seen(t->seen_name, NAME_SETS, (const uint8_t *)r->name, head[1], &j->names, NAMES, &added);
    if (no == NONE)
        return 0;
    if (added && j->step == S_CHECK) {
        t->name_len[no / CHUNK] = (uint16_t)(t->name_len[no / CHUNK] + 2 + head[1]);
        j->name_bytes += 2u + head[1];
    } else if (added && j->step == S_NAMES) {
        put(j, head, 2);
        put(j, r->name, head[1]);
    }
    return no + 1;
}

/* @v (country, place) as entry *@other of the list of places in another
 * country: 1, or 0 if that is full. The last entry is kept for NONE, which
 * the readers take as no place */
static uint32_t elsewhere(struct job *j, uint32_t v, uint32_t *other)
{
    struct tables *t = &j->m.t;

    for (uint32_t i = j->others; i-- > 0;)
        if (t->other[i] == v) {
            *other = i;
            return 1;
        }
    if (v != NONE && j->others - j->nowhere == OTHERS - 1)
        return 0;
    j->nowhere |= v == NONE;
    *other = j->others;
    t->other[j->others++] = v;
    return 1;
}

static uint32_t no_place(struct job *j, uint32_t *other)
{
    j->unplaced++;
    return elsewhere(j, NONE, other);
}

/* the place's number in the record: 1 *@other, else its entry + 2. (0 is
 * "as the record before", not none: never written) */
static uint32_t place_of(struct job *j, const struct ids_rec *r, uint32_t *other)
{
    struct tables *t = &j->m.t;
    uint32_t c = country_no(j, r->country), state = 0xFFFF, no;
    uint8_t text[48], *home = &t->prefix[r->id / 10000];
    int n, added, same = 0;

    if (c == NONE)
        return no_place(j, other);
    format((char *)text + 2, 40, "%s", r->city);
    if (r->state[0] && (state = state_no(j, r->state)) == NONE) {
        state = 0xFFFF;                 /* no room for one more: after the city, if that has the room */
        if (strlen(r->city) + 2 + strlen(r->state) < 40)
            format((char *)text + 2, 40, "%s%s%s", r->city, r->city[0] ? ", " : "", r->state);
    }
    text[0] = (uint8_t)(state >> 8);
    text[1] = (uint8_t)state;
    n = 2 + (int)strlen((char *)text + 2);
    no = seen(t->seen_place, PLACE_SETS, text, n, &j->places, PLACES, &added);
    if (no == NONE)
        return no_place(j, other);
    if (added) {
        uint8_t head[2];

        while (no % CHUNK && same < n && same < t->place_n && text[same] == t->place[same])
            same++;
        head[0] = (uint8_t)same;
        head[1] = (uint8_t)(n - same);
        if (j->step == S_CHECK) {
            t->place_len[no / CHUNK] = (uint16_t)(t->place_len[no / CHUNK] + 2 + head[1]);
            j->place_bytes += 2u + head[1];
        } else if (j->step == S_PLACES) {
            put(j, head, 2);
            put(j, text + same, head[1]);
        }
        memcpy(t->place, text, (size_t)n);
        t->place_n = n;
    }
    if (*home == 0xFF)
        *home = (uint8_t)c;             /* the first with these digits says the country */
    if (*home == c)
        return no + 2;
    return elsewhere(j, c << 24 | no, other) ? 1 : no_place(j, other);
}

/* ---- a block of records, bit packed ---- */

static void bits(struct job *j, uint32_t v, int width)
{
    uint8_t *b = j->m.t.block + 4;

    for (int i = width - 1; i >= 0; i--, j->bit++)
        if (j->bit < (int)BLOCK_BITS && v >> i & 1)
            b[j->bit / 8] = (uint8_t)(b[j->bit / 8] | 0x80 >> j->bit % 8);
}

static void num(struct job *j, int field, uint32_t v)
{
    uint32_t c = 0;

    while (c < 3 && v >= 1u << WIDTH[field][c])
        v -= 1u << WIDTH[field][c++];
    bits(j, c, 2);
    bits(j, v, WIDTH[field][c]);
}

static void word(struct job *j, const char *t)
{
    int n = (int)strlen(t);

    bits(j, (uint32_t)n, 8);
    for (int i = 0; i < n; i++)
        bits(j, (uint8_t)t[i], 8);
}

static void block_end(struct job *j)
{
    struct tables *t = &j->m.t;

    t->block[0] = 0xD1;
    t->block[1] = 0;
    t->block[2] = (uint8_t)j->in_block;
    t->block[3] = (uint8_t)(j->in_block >> 8);
    if (j->step == S_BLOCKS)
        put(j, t->block, BLOCK);
    memset(t->block, 0, BLOCK);
    j->bit = j->in_block = 0;
}

/* @r after the records before it: 0, or -IDW_BIG */
static int record(struct job *j, const struct ids_rec *r)
{
    struct tables *t = &j->m.t;
    uint32_t other = 0, name = name_of(j, r), place = place_of(j, r, &other);
    int from;

    for (;;) {
        from = j->bit;
        if (j->in_block)
            num(j, F_DELTA, r->id - j->last);
        num(j, F_CALL, 1);
        word(j, r->call);
        num(j, F_NAME, name);
        if (!name)
            word(j, r->name);
        num(j, F_PLACE, place);
        if (place == 1)
            num(j, F_OTHER, other);
        if (j->bit <= (int)BLOCK_BITS)
            break;
        /* not in this block: what of it was written taken back */
        for (uint32_t i = 4 + (uint32_t)from / 8, keep = 0xFF00u >> from % 8; i < BLOCK; i++, keep = 0)
            t->block[i] = (uint8_t)(t->block[i] & keep);
        block_end(j);
    }
    if (!j->in_block) {
        if (j->blocks == BLOCKS)
            return -IDW_BIG;
        t->first[j->blocks++] = r->id;
    }
    j->in_block++;
    j->last = r->id;
    j->records++;
    return 0;
}

/* a reading of the list begins: what each decides again set back */
static void reading(struct job *j, int step)
{
    struct tables *t = &j->m.t;

    j->step = step;
    memset(t->seen_name, 0, sizeof t->seen_name);
    memset(t->seen_place, 0, sizeof t->seen_place);
    memset(t->block, 0, sizeof t->block);
    t->place_n = 0;
    j->last = j->records = j->skipped = j->unplaced = j->blocks = 0;
    j->names = j->places = 0;
    j->bit = j->in_block = 0;
    in_begin(j);
}

static void first_reading(struct job *j)
{
    memset(&j->m.t, 0, sizeof j->m.t);
    memset(j->m.t.prefix, 0xFF, sizeof j->m.t.prefix);
    j->countries = j->states = j->others = j->nowhere = 0;
    j->state_used = 0;
    j->name_bytes = j->place_bytes = 0;
    reading(j, S_CHECK);
}

/* ---- the file's parts that are not read from the list ---- */

static uint32_t chunks(uint32_t n)
{
    return (n + CHUNK - 1) / CHUNK;
}

/* a list's count and where each 16th entry is, from @len, the bytes of each 16 */
static void list_head(struct job *j, uint32_t n, const uint16_t *len)
{
    uint32_t at = 4 + 4 * chunks(n);

    put32(j, n);
    for (uint32_t i = 0; i < chunks(n); i++) {
        put32(j, at);
        at += len[i];
    }
}

/* the first reading is done: the header, written first */
static int head(struct job *j)
{
    static const char magic[8] = "ODID\1\0\0";
    uint32_t h[20], at = j->blocks * BLOCK, size, cluster, clusters;
    uint8_t zero[64] = { 0 };

    size = 0;
    for (uint32_t i = 0; i < j->countries; i++)
        size += 2 + (uint32_t)strlen(j->m.t.country[i]);
    memset(h, 0, sizeof h);
    memcpy(&h[0], magic, 8);
    h[2] = j->records;
    h[3] = j->blocks;
    h[4] = j->countries;
    h[5] = HEAD;
    h[8] = at;                                  /* the blocks' first IDs */
    h[9] = at += 4 * j->blocks;                 /* the countries of the IDs' first digits */
    h[10] = at += sizeof j->m.t.prefix;         /* the countries' names */
    h[11] = at += 4 + 4 * chunks(j->countries) + size;  /* each country's lists: here the same ones */
    at += 12 * j->countries;
    at += 4;                                    /* (a list of nothing) */
    at += 4 + 4 * chunks(j->states) + (uint32_t)j->state_used;
    h[12] = at;                                 /* the first names */
    j->place_list = at += 4 + 4 * chunks(j->names) + j->name_bytes;
    h[13] = at += 4 + 4 * chunks(j->places) + j->place_bytes;   /* the places in other countries */
    h[6] = j->db_size = at + 4 * j->others;
    memcpy(&h[14], WIDTH, sizeof WIDTH);
    h[19] = crc32(h, 76);
    fat_size(&clusters, &cluster);
    if (!cluster || (HEAD + j->db_size) / cluster >= MAP_MAX)
        return -IDW_BIG;
    out_begin(j);
    put(j, h, sizeof h);
    for (uint32_t n = HEAD - sizeof h; n; n -= n < sizeof zero ? n : sizeof zero)
        put(j, zero, n < sizeof zero ? n : sizeof zero);
    return 0;
}
_Static_assert(sizeof WIDTH == 20, "the header's classes");

/* after the blocks: the lists kept in RAM, and the names' head */
static void middle(struct job *j)
{
    struct tables *t = &j->m.t;
    uint32_t at, none, states;

    for (uint32_t i = 0; i < j->blocks; i++)
        put32(j, t->first[i]);
    put(j, t->prefix, sizeof t->prefix);
    put32(j, j->countries);
    at = 4 + 4 * chunks(j->countries);
    for (uint32_t i = 0; i < j->countries; i++) {
        if (i % CHUNK == 0)
            put32(j, at);
        at += 2 + (uint32_t)strlen(t->country[i]);
    }
    for (uint32_t i = 0; i < j->countries; i++) {
        uint8_t h[2] = { 0, (uint8_t)strlen(t->country[i]) };

        put(j, h, 2);
        put(j, t->country[i], h[1]);
    }
    none = j->out_size - HEAD + 12 * j->countries;
    states = none + 4;
    for (uint32_t i = 0; i < j->countries; i++) {
        put32(j, none);                 /* call sign beginnings: each call is whole in its record */
        put32(j, states);
        put32(j, j->place_list);
    }
    put32(j, 0);
    put32(j, j->states);
    for (uint32_t i = 0; i < j->states; i += CHUNK)
        put32(j, 4 + 4 * chunks(j->states) + t->state_at[i]);
    put(j, t->state, (uint32_t)j->state_used);
    list_head(j, j->names1, t->name_len);
}

/* ---- a list not in order: runs sorted in RAM, then merged ---- */

static int quoted(char *to, const char *s)
{
    int n = 0;

    to[n++] = '"';
    for (; *s; s++) {
        if (*s == '"')
            to[n++] = '"';
        to[n++] = *s;
    }
    to[n++] = '"';
    return n;
}

/* @r as a line of the same kind of list; LINE_MAX holds the longest */
static int line_of(char *to, const struct ids_rec *r)
{
    const char *f[5] = { r->call, r->name, r->city, r->state, r->country };
    int n = format(to, 12, "%u", (unsigned)r->id);

    for (int i = 0; i < 5; i++) {
        to[n++] = ',';
        n += quoted(to + n, f[i]);
    }
    to[n++] = '\n';
    return n;
}
_Static_assert(LINE_MAX >= 8 + 2 * (15 + 47 + 39 + 31 + 31) + 5 * 3 + 1, "a line of quotes");

static const char SORT_HEAD[] = "ID,CALL,NAME,CITY,STATE,COUNTRY\n";

static const char *sort_name(int i)
{
    return i & 1 ? IDS_SORT_B : IDS_SORT_A;
}

static void sort_begin(struct job *j)
{
    j->sorted = 1;
    j->sum1 = 0;
    j->merges = 2;                      /* (a guess for the progress until the runs are counted) */
    memset(&j->m.s, 0, sizeof j->m.s);
    j->step = S_RUNS;
    j->skipped = 0;
    in_begin(j);
    out_begin(j);
    put(j, SORT_HEAD, sizeof SORT_HEAD - 1);
    j->m.s.run[0] = j->out_size;
}

static int line_before(const struct sorter *s, int a, int b)
{
    return s->u.r.line[a].id != s->u.r.line[b].id ? s->u.r.line[a].id < s->u.r.line[b].id
                                                  : s->u.r.line[a].at < s->u.r.line[b].at;
}

static void sift(struct sorter *s, int i, int n)
{
    for (;;) {
        int k = 2 * i + 1;
        uint32_t id, at;

        if (k >= n)
            return;
        if (k + 1 < n && line_before(s, k, k + 1))
            k++;
        if (!line_before(s, i, k))
            return;
        id = s->u.r.line[i].id, at = s->u.r.line[i].at;
        s->u.r.line[i] = s->u.r.line[k];
        s->u.r.line[k].id = id, s->u.r.line[k].at = at;
        i = k;
    }
}

/* the lines in RAM in the order of their IDs (equal ones as they came) */
static void run_sort(struct sorter *s)
{
    for (int i = s->n / 2; i-- > 0;)
        sift(s, i, s->n);
    for (int n = s->n - 1; n > 0; n--) {
        uint32_t id = s->u.r.line[0].id, at = s->u.r.line[0].at;

        s->u.r.line[0] = s->u.r.line[n];
        s->u.r.line[n].id = id, s->u.r.line[n].at = at;
        sift(s, 0, n);
    }
}

/* the next line of @w's run: 0, or a card's error */
static int way_next(struct way *w)
{
    int n = 0, r;

    w->len = 0;
    w->id = 0;
    while (w->base + (uint32_t)w->pos < w->end) {
        if (w->pos == w->n) {
            uint32_t at = w->base + (uint32_t)w->n, k = w->end - at;

            if (k > WAY_BUF)
                k = WAY_BUF;
            if ((r = fat_read_at(&w->rd, at, w->buf, k)))
                return r;
            w->base = at;
            w->n = (int)k;
            w->pos = 0;
        }
        if (n == LINE_MAX)
            return E_VERIFY;            /* not what was written */
        w->line[n++] = (char)w->buf[w->pos];
        if (w->buf[w->pos++] == '\n') {
            for (int i = 0; i < n && w->line[i] >= '0' && w->line[i] <= '9'; i++)
                w->id = w->id * 10 + (uint32_t)(w->line[i] - '0');
            w->len = n;
            return 0;
        }
    }
    return n ? E_VERIFY : 0;
}

/* the next runs of the file, WAYS at most, opened: 0 or an error */
static int ways_open(struct job *j)
{
    struct sorter *s = &j->m.s;
    int r;

    s->k = 0;
    for (; s->k < WAYS && s->done + s->k < s->runs; s->k++) {
        struct way *w = &s->u.w[s->k];
        uint32_t at = s->run[s->done + s->k], n;

        fat_reader_open(&w->rd, j->cluster, j->size);
        w->end = s->run[s->done + s->k + 1];
        w->base = at & ~511u;
        n = w->end - w->base;
        if (n > WAY_BUF)
            n = WAY_BUF;
        if ((r = fat_read_at(&w->rd, w->base, w->buf, n)))
            return r;
        w->n = (int)n;
        w->pos = (int)(at - w->base);
        if ((r = way_next(w)))
            return r;
    }
    return 0;
}

/* the file just written is the next one read; the one before, if ours, goes */
static int sort_file(struct job *j, int level)
{
    uint32_t size;
    int r;

    if ((r = out_end(j, sort_name(level))) || (r = fat_find_in(j->dir, sort_name(level), 0, &j->cluster, &size)))
        return r;
    if (size != j->out_size)
        return E_VERIFY;
    j->size = size;
    if (level)
        (void)fat_done(fat_delete(j->dir, sort_name(level - 1)));
    return 0;
}

static int sorting(struct job *j)
{
    struct sorter *s = &j->m.s;
    int r, k;

    switch (j->step) {
    case S_RUNS:
        r = in_next(j);
        if (r < 0 || r == IN_MORE)
            return r < 0 ? r : 0;
        if (r == IN_REC) {
            s->u.r.line[s->n].id = j->csv.rec.id;
            s->u.r.line[s->n++].at = (uint32_t)s->used;
            s->used += line_of(s->u.r.text + s->used, &j->csv.rec);
        }
        if (r == IN_END || s->n == RUN_LINES || s->used > (int)sizeof s->u.r.text - LINE_MAX) {
            if (r == IN_END)
                s->done = 1;            /* the last of them */
            run_sort(s);
            s->k = 0;
            j->step = S_RUN_OUT;
        }
        return 0;
    case S_RUN_OUT:
        for (int i = 0; i < 16 && s->k < s->n; i++, s->k++) {
            const char *t = s->u.r.text + s->u.r.line[s->k].at;

            put(j, t, (uint32_t)((const char *)strchr(t, '\n') + 1 - t));
        }
        if (j->out_error)
            return -why_of(j->out_error);
        if (s->k < s->n)
            return 0;
        if (s->n) {
            if (s->runs == RUNS)
                return -IDW_BIG;
            s->run[++s->runs] = j->out_size;
        }
        s->n = s->used = 0;
        j->step = S_RUNS;
        if (!s->done)
            return 0;
        for (j->merges = 0, k = s->runs; k > 1; k = (k + WAYS - 1) / WAYS)
            j->merges++;
        j->lost = j->csv.skipped;       /* (the sorted list has none of those lines) */
        if ((r = sort_file(j, 0)))
            return -why_of(r);
        break;                          /* merged, if more than one */
    case S_MERGE_IN:
        if ((r = ways_open(j)))
            return -why_of(r);
        j->step = S_MERGE;
        return 0;
    case S_MERGE: {
        struct way *w = 0;

        for (k = 0; k < s->k; k++)      /* the smallest ID, of equal ones the earlier run's */
            if (s->u.w[k].len && (!w || s->u.w[k].id < w->id))
                w = &s->u.w[k];
        if (w) {
            put(j, w->line, (uint32_t)w->len);
            r = j->out_error ? j->out_error : way_next(w);
            return r ? -why_of(r) : 0;
        }
        s->done += s->k;
        s->run[++s->out] = j->out_size; /* (behind the runs still read) */
        j->step = S_MERGE_IN;
        if (s->done < s->runs)
            return 0;
        if ((r = sort_file(j, s->level + 1)))
            return -why_of(r);
        s->level++;
        s->runs = s->out;
        break;
    }
    default:
        return -IDW_CARD;
    }
    /* a file of sorted runs is there: merged again, or done */
    s->done = s->out = 0;
    if (s->runs <= 1) {
        first_reading(j);
        return 0;
    }
    j->step = S_MERGE_IN;
    out_begin(j);
    put(j, SORT_HEAD, sizeof SORT_HEAD - 1);    /* as long as the one before: run[0] is the same */
    return 0;
}

/* ---- the readings ---- */

/* the files of a job that is over, or that a power cut ended */
static void sweep(uint32_t dir, int old)
{
    static const char *const names[] = { IDS_NEW, IDS_SORT_A, IDS_SORT_B, IDS_WAS };
    uint32_t c, s;

    for (int i = 0; i < 3 + old; i++)
        if (!fat_find_in(dir, names[i], 0, &c, &s))
            (void)fat_done(fat_delete(dir, names[i]));
}

/* a reading is done: 0 go on, or why not */
static int read_done(struct job *j)
{
    uint32_t cluster, size;
    int r;

    if (j->in_block)
        block_end(j);
    if (j->step == S_CHECK) {
        if (!j->records || j->lost + j->csv.skipped > j->records)
            return -IDW_EMPTY;
        j->sum1 = j->sum;
        j->records1 = j->records, j->names1 = j->names, j->places1 = j->places, j->blocks1 = j->blocks;
        j->others1 = j->others, j->countries1 = j->countries, j->states1 = j->states;
        if ((r = head(j)))
            return r;
        reading(j, S_BLOCKS);
    } else {
        if (j->sum != j->sum1 || j->records != j->records1 || j->names != j->names1 || j->places != j->places1 ||
            j->blocks != j->blocks1 || j->others != j->others1 || j->countries != j->countries1 || j->states != j->states1)
            return -IDW_CHANGED;
        if (j->step == S_BLOCKS) {
            middle(j);
            reading(j, S_NAMES);
        } else if (j->step == S_NAMES) {
            if (j->out_size != HEAD + j->place_list)
                return -IDW_CHANGED;
            list_head(j, j->places1, j->m.t.place_len);
            reading(j, S_PLACES);
        } else {
            for (uint32_t i = 0; i < j->others; i++)
                put32(j, j->m.t.other[i]);
            if (!j->out_error && j->out_size != HEAD + j->db_size)
                return -IDW_CHANGED;
            if ((r = out_end(j, IDS_NEW)))
                return -why_of(r);
            /* read back: what the card has is what was written */
            if ((r = fat_find_in(j->dir, IDS_NEW, 0, &cluster, &size)))
                return -why_of(r);
            if (size != j->out_size)
                return -IDW_CARD;
            fat_reader_open(&j->rd, cluster, size);
            j->step = S_VERIFY;
            j->at = j->sum = 0;
        }
    }
    return j->out_error ? -why_of(j->out_error) : 0;
}

/* the new file checked: IDS.BIN from here. 0 or an error, the old one there */
static int swap(uint32_t dir)
{
    uint32_t c, s;
    int had = !fat_find_in(dir, IDS_FILE, 0, &c, &s), r;

    if (!fat_find_in(dir, IDS_WAS, 0, &c, &s) && (r = fat_done(fat_delete(dir, IDS_WAS))))
        return r;
    if (had && (r = fat_rename(dir, IDS_FILE, IDS_WAS)))
        return r;
    if ((r = fat_rename(dir, IDS_NEW, IDS_FILE))) {
        if (had)
            (void)fat_rename(dir, IDS_WAS, IDS_FILE);
        return r;
    }
    return 0;
}

/* a little more: 0 go on, 1 done, -IDW_* */
static int work(struct job *j)
{
    int r;

    if (j->step >= S_RUNS && j->step <= S_MERGE)
        return sorting(j);
    if (j->step == S_VERIFY) {
        uint32_t n = j->out_size - j->at;

        if (n > sizeof j->buf)
            n = sizeof j->buf;
        if (n) {
            if ((r = fat_read_at(&j->rd, j->at, j->buf, n)))
                return -why_of(r);
            j->sum = crc32_more(j->sum, j->buf, n);
            j->at += n;
            return 0;
        }
        if (j->sum != j->out_crc)
            return -IDW_CARD;
        if ((r = swap(j->dir)))
            return -why_of(r);
        return 1;
    }
    r = in_next(j);
    if (r < 0 || r == IN_MORE)
        return r < 0 ? r : 0;
    j->skipped = j->lost + j->csv.lines - j->records - (r == IN_REC);    /* no record, or an ID again */
    if (r == IN_END)
        return read_done(j);
    if (j->records && j->csv.rec.id <= j->last) {
        if (j->csv.rec.id == j->last)
            return 0;                   /* the same ID again: the first is kept */
        if (j->sorted || j->step != S_CHECK)
            return -IDW_CHANGED;        /* (it was in order before) */
        sort_begin(j);
        return 0;
    }
    if ((r = record(j, &j->csv.rec)))
        return r;
    return j->out_error ? -why_of(j->out_error) : 0;
}

/* ---- the job ---- */

static int begin(void)
{
    uint32_t clusters, cluster, dir, c, size, chunk;
    struct job *j;
    int r;

    if (!ic705_dir)
        return IDW_NOCARD;
    if ((r = sdp_find(SDP_CONFIG, IDS_CSV, &dir, &c, &size)))
        return r == E_NOFILE ? IDW_NOFILE : why_of(r);
    fat_size(&clusters, &cluster);
    if (!cluster || cluster > 64u * 1024)
        return IDW_CARD;
    /* whole clusters, and not a write for every small one */
    for (chunk = cluster; chunk < 32u * 1024;)
        chunk *= 2;
    if (!heap_room(sizeof *j + chunk) || !(j = pvPortMalloc(sizeof *j)))
        return IDW_MEMORY;
    memset(j, 0, sizeof *j);
    J = j;
    if (!(j->chunk = pvPortMalloc(chunk)))
        return IDW_MEMORY;
    j->chunk_size = chunk;
    if ((r = fat_find_stamp(dir, IDS_CSV, 0, &j->cluster, &j->size, &j->stamp)) ||
        (r = sdp_write_dir(SDP_CONFIG, (uint16_t)(j->stamp >> 16), (uint16_t)j->stamp, &j->dir)))
        return why_of(r);
    if (!j->size)
        return IDW_COLUMNS;
    sweep(j->dir, 0);
    LOGI("%s: %lu bytes, read", IDS_CSV, (unsigned long)j->size);
    first_reading(j);
    return 0;
}

static void finish(int state, int why)
{
    struct job *j = J;
    struct ids_make_status s;

    if (j) {
        progress(j, 0, 0);              /* (a short list is done in one turn) */
        if (j->out.first)
            fat_stream_cancel(&j->out);
        if (ic705_dir && j->dir)
            sweep(j->dir, state == IDM_DONE);
        if (j->chunk)
            vPortFree(j->chunk);
        vPortFree(j);
    }
    J = 0;
    taskENTER_CRITICAL();
    st.state = state;
    st.why = why;
    if (state == IDM_DONE)
        st.pct = 100;
    want = stop = 0;
    s = st;
    taskEXIT_CRITICAL();
    if (state == IDM_DONE) {
        ids_reload();
        LOGI("%s: made, %lu records%s; %lu lines passed over, %lu without a place", IDS_FILE, (unsigned long)s.records,
             s.sorted ? " (sorted)" : "", (unsigned long)s.skipped, (unsigned long)s.unplaced);
    } else if (state == IDM_FAILED) {
        LOGW("%s: not made (%d); the one there stays", IDS_FILE, why);
    }
}

/* after a power cut: between the two renames the new file is whole and
 * checked (the old one has given up its name only then), so it gets it */
static void mend(void)
{
    uint32_t dir, c, s;

    if (sdp_write_dir(SDP_CONFIG, 0, 0, &dir))
        return;
    if (fat_find_in(dir, IDS_FILE, 0, &c, &s) == E_NOFILE && !fat_find_in(dir, IDS_WAS, 0, &c, &s)) {
        int r = fat_find_in(dir, IDS_NEW, 0, &c, &s) ? fat_rename(dir, IDS_WAS, IDS_FILE)
                                                     : fat_rename(dir, IDS_NEW, IDS_FILE);

        if (r)
            return;                     /* tried again at the next start */
        LOGW("%s: a cut change finished", IDS_FILE);
    }
    sweep(dir, 1);
}

void ids_make_poll(void)
{
    uint32_t t0 = ticks();
    int r = 0;

    if (!mended && ic705_dir) {
        mended = 1;
        mend();
    }
    if (want && !J) {
        want = 0;
        if ((r = begin()))
            finish(IDM_FAILED, r);
        return;
    }
    if (!J)
        return;
    if (stop) {
        finish(IDM_STOPPED, 0);
        return;
    }
    for (int i = 1; !r && (i & 15 || ticks() - t0 < TURN); i++)
        r = work(J);
    if (r)
        finish(r > 0 ? IDM_DONE : IDM_FAILED, r > 0 ? 0 : -r);
    else
        progress(J, J->step == S_MERGE ? J->out_size : J->at, J->step == S_VERIFY ? J->out_size : J->size);
}

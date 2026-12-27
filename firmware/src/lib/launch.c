/* The launch block between ShackBox and a card app: see launch.h */
#include "launch.h"
#include "lib.h"

static uint32_t get32(const uint8_t *b)
{
    return b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

static unsigned get16(const uint8_t *b)
{
    return b[0] | (unsigned)b[1] << 8;
}

static void put32(uint8_t *b, uint32_t v)
{
    b[0] = (uint8_t)v;
    b[1] = (uint8_t)(v >> 8);
    b[2] = (uint8_t)(v >> 16);
    b[3] = (uint8_t)(v >> 24);
}

static void put16(uint8_t *b, unsigned v)
{
    b[0] = (uint8_t)v;
    b[1] = (uint8_t)(v >> 8);
}

const char *launch_why(int r)
{
    switch (r) {
    case LAUNCH_OK:          return "ok";
    case LAUNCH_NONE:        return "none";
    case LAUNCH_BAD_VERSION: return "version 0";
    case LAUNCH_BAD_SIZE:    return "longer than its half";
    case LAUNCH_BAD_CRC:     return "checksum wrong";
    case LAUNCH_STALE:       return "from another start";
    default:                 return "?";
    }
}

/* ------------------------------------------------------------ writing */

void launch_w_begin(struct launch_w *w, uint8_t *half, unsigned size)
{
    w->half = half;
    w->size = size;
    w->used = 0;
    w->full = 0;
}

int launch_w_add(struct launch_w *w, int tag, const void *data, unsigned len)
{
    uint8_t *at;

    if (tag <= 0 || tag > 255 || len > 255 || LAUNCH_HEAD + w->used + 2 + len > w->size) {
        w->full |= len <= 255 && tag > 0 && tag <= 255;
        return -1;
    }
    at = w->half + LAUNCH_HEAD + w->used;
    at[0] = (uint8_t)tag;
    at[1] = (uint8_t)len;
    if (len)
        memcpy(at + 2, data, len);
    w->used += 2 + len;
    return 0;
}

int launch_w_text(struct launch_w *w, int tag, const char *s)
{
    return launch_w_add(w, tag, s, strlen(s));
}

void launch_w_seal(struct launch_w *w, uint32_t magic, uint32_t seq)
{
    uint8_t *h = w->half;

    put32(h + 12, crc32(h + LAUNCH_HEAD, w->used));
    put32(h + 8, seq);
    put16(h + 6, w->used);
    put16(h + 4, LAUNCH_VERSION);
    __asm__ volatile("" ::: "memory");  /* the rest in place before the magic */
    put32(h, magic);
}

void launch_clear(uint8_t *half)
{
    memset(half, 0, LAUNCH_HEAD);
}

/* the number, and as the RAM never has it by itself after power-on */
#define KEPT_MAGIC 0x4B584253u          /* "SBXK" */
uint32_t launch_kept_get(const uint8_t *kept)
{
    uint32_t w[3];

    memcpy(w, kept, sizeof w);
    return w[0] == KEPT_MAGIC && w[2] == ~w[1] ? w[1] : 0;
}

void launch_kept_put(uint8_t *kept, uint32_t n)
{
    uint32_t w[3] = { KEPT_MAGIC, n, ~n };

    memcpy(kept, w, sizeof w);
}

/* ------------------------------------------------------------ reading */

int launch_r_open(struct launch_r *r, const uint8_t *half, unsigned size, uint32_t magic, uint32_t seq)
{
    unsigned used;

    r->rec = half + LAUNCH_HEAD;
    r->used = 0;
    r->at = 0;
    if (size < LAUNCH_HEAD || get32(half) != magic)
        return LAUNCH_NONE;
    if (get16(half + 4) == 0)
        return LAUNCH_BAD_VERSION;
    used = get16(half + 6);
    if (used > size - LAUNCH_HEAD)
        return LAUNCH_BAD_SIZE;
    if (get32(half + 12) != crc32(half + LAUNCH_HEAD, used))
        return LAUNCH_BAD_CRC;
    if (get32(half + 8) != seq)
        return LAUNCH_STALE;
    r->used = used;
    return LAUNCH_OK;
}

int launch_r_next(struct launch_r *r, int *tag, const uint8_t **data, unsigned *len)
{
    unsigned n;

    if (r->at + 2 > r->used)
        return 0;
    n = r->rec[r->at + 1];
    if (r->at + 2 + n > r->used) {      /* cut short: the end */
        r->at = r->used;
        return 0;
    }
    *tag = r->rec[r->at];
    *data = r->rec + r->at + 2;
    *len = n;
    r->at += 2 + n;
    return 1;
}

static int printable(const void *data, unsigned len)
{
    const uint8_t *d = data;

    for (unsigned i = 0; i < len; i++)
        if (d[i] < ' ' || d[i] > '~')
            return 0;
    return 1;
}

/* @len bytes of text into @out (@size bytes): cut to fit, NUL-ended */
static void text_in(char *out, unsigned size, const uint8_t *d, unsigned len)
{
    unsigned n = len < size - 1 ? len : size - 1;

    memcpy(out, d, n);
    out[n] = 0;
}

void launch_tune_put(uint8_t *b, const struct launch_tune *t)
{
    b[0] = t->rx;
    put32(b + 1, t->hz);
    b[5] = t->mode;
}

/* a record's fixed fields as a prefix: the first @len bytes of it (a
 * longer record's tail not known here, a shorter one's missing ones 0) */
static const uint8_t *prefix(uint8_t *tmp, unsigned want, const uint8_t *d, unsigned len)
{
    memset(tmp, 0, want);
    memcpy(tmp, d, len < want ? len : want);
    return tmp;
}

void launch_tune_get(const uint8_t *d, unsigned len, struct launch_tune *t)
{
    uint8_t tmp[LAUNCH_TUNE_LEN];
    const uint8_t *b = prefix(tmp, sizeof tmp, d, len);

    t->rx = b[0];
    t->hz = get32(b + 1);
    t->mode = b[5];
}

/* ---------------------------------------------------------------- IN */

void launch_in_init(struct launch_in *in)
{
    memset(in, 0, sizeof *in);
}

static int key_char(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
}

/* "k=v" as one: 1 */
static int kv_ok(const char *kv, unsigned n)
{
    unsigned k = 0;

    while (k < n && key_char(kv[k]))
        k++;
    if (k < 1 || k > LAUNCH_KEY_MAX || k >= n || kv[k] != '=' || n > LAUNCH_ARG_MAX)
        return 0;
    for (unsigned i = k + 1; i < n; i++)
        if (kv[i] < ' ' || kv[i] > '~')
            return 0;
    return 1;
}

static int add_arg(struct launch_in *in, const char *kv, unsigned n)
{
    if (!kv_ok(kv, n) || in->args_len + n + 1 > sizeof in->args || in->n_args == 255)
        return -1;
    memcpy(in->args + in->args_len, kv, n);
    in->args[in->args_len + n] = 0;
    in->args_len += n + 1;
    in->n_args++;
    return 0;
}

int launch_in_add_arg(struct launch_in *in, const char *kv)
{
    return add_arg(in, kv, strlen(kv));
}

const char *launch_in_arg(const struct launch_in *in, const char *key)
{
    unsigned kn = strlen(key);

    for (unsigned at = 0; at < in->args_len && at < sizeof in->args; ) {
        const char *a = in->args + at;
        unsigned n = 0, i;

        while (at + n < in->args_len && at + n < sizeof in->args && a[n])
            n++;
        for (i = 0; i < kn && i < n && (a[i] | 0x20) == (key[i] | 0x20) && a[i] != '='; i++)
            ;
        if (i == kn && kn && i < n && a[i] == '=')
            return a + i + 1;
        at += n + 1;
    }
    return 0;
}

int launch_in_put(uint8_t *half, uint32_t seq, const struct launch_in *in)
{
    struct launch_w w;
    uint8_t b[LAUNCH_TUNE_LEN];
    int r = 0;

    launch_w_begin(&w, half, LAUNCH_IN_SIZE);
    if (in->source)
        r |= launch_w_add(&w, LT_SOURCE, &in->source, 1);
    if (in->has_tune) {
        launch_tune_put(b, &in->tune);
        r |= launch_w_add(&w, LT_TUNE, b, LAUNCH_TUNE_LEN);
    }
    if (in->has_cp) {
        uint8_t c[LAUNCH_CP_LEN];

        launch_cp_put(c, &in->cp);
        r |= launch_w_add(&w, LT_CP, c, sizeof c);
    }
    for (unsigned at = 0; at < in->args_len && at < sizeof in->args; ) {
        unsigned n = strlen(in->args + at);

        r |= launch_w_add(&w, LT_ARG, in->args + at, n);
        at += n + 1;
    }
    launch_w_seal(&w, LAUNCH_IN_MAGIC, seq);
    return r ? -1 : 0;
}

int launch_in_get(const uint8_t *half, uint32_t seq, struct launch_in *in)
{
    struct launch_r r;
    const uint8_t *d;
    unsigned len;
    int tag, res = launch_r_open(&r, half, LAUNCH_IN_SIZE, LAUNCH_IN_MAGIC, seq);

    launch_in_init(in);
    if (res != LAUNCH_OK)
        return res;
    while (launch_r_next(&r, &tag, &d, &len)) {
        switch (tag) {
        case LT_SOURCE:
            in->source = len ? d[0] : 0;
            break;
        case LT_TUNE:
            launch_tune_get(d, len, &in->tune);
            in->has_tune = 1;
            break;
        case LT_CP:
            in->has_cp = (uint8_t)launch_cp_get(d, len, &in->cp);
            break;
        case LT_ARG:
            add_arg(in, (const char *)d, len);  /* a bad one or no room: left out */
            break;
        default:
            in->unknown++;
            break;
        }
    }
    return LAUNCH_OK;
}

/* --------------------------------------------------------------- OUT */

void launch_out_begin(struct launch_w *w, uint8_t *half, uint32_t seq)
{
    launch_w_begin(w, half, LAUNCH_OUT_SIZE);
    launch_w_seal(w, LAUNCH_OUT_MAGIC, seq);
}

int launch_out_add(struct launch_w *w, uint32_t seq, int tag, const void *data, unsigned len)
{
    unsigned max = tag == LT_TUNED ? 255 : tag == LT_LOG ? LAUNCH_LOG_MAX : tag == LT_MSG ? LAUNCH_MSG_MAX : 0;

    if (!max || len > max || (tag != LT_TUNED && !printable(data, len)) || launch_w_add(w, tag, data, len))
        return -1;
    launch_w_seal(w, LAUNCH_OUT_MAGIC, seq);
    return 0;
}

int launch_out_text(struct launch_w *w, uint32_t seq, int tag, const char *s)
{
    return launch_out_add(w, seq, tag, s, strlen(s));
}

int launch_out_tuned(struct launch_w *w, uint32_t seq, const struct launch_tune *t)
{
    uint8_t b[LAUNCH_TUNE_LEN];

    launch_tune_put(b, t);
    return launch_out_add(w, seq, LT_TUNED, b, sizeof b);
}

int launch_out_get(const uint8_t *half, uint32_t seq, struct launch_out *o)
{
    struct launch_r r;
    struct launch_tune t;
    const uint8_t *d;
    unsigned len;
    int tag, res = launch_r_open(&r, half, LAUNCH_OUT_SIZE, LAUNCH_OUT_MAGIC, seq);

    memset(o, 0, sizeof *o);
    if (res != LAUNCH_OK)
        return res;
    while (launch_r_next(&r, &tag, &d, &len)) {
        switch (tag) {
        case LT_TUNED:
            launch_tune_get(d, len, &t);
            if (t.rx == 0) {            /* the main receiver's: this ShackBox has one */
                o->tuned = t;
                o->has_tuned = 1;
            }
            break;
        case LT_LOG:
            o->n_log++;
            break;
        case LT_MSG:
            if (printable(d, len))
                text_in(o->msg, sizeof o->msg, d, len);
            break;
        default:
            o->unknown++;
            break;
        }
    }
    return LAUNCH_OK;
}

int launch_out_log(const uint8_t *half, uint32_t seq, int i, char *out, int size)
{
    struct launch_r r;
    const uint8_t *d;
    unsigned len;
    int tag;

    if (size < 1 || launch_r_open(&r, half, LAUNCH_OUT_SIZE, LAUNCH_OUT_MAGIC, seq) != LAUNCH_OK)
        return -1;
    while (launch_r_next(&r, &tag, &d, &len))
        if (tag == LT_LOG && i-- == 0) {
            text_in(out, (unsigned)size, d, len);
            return (int)strlen(out);
        }
    return -1;
}

/* ------------------------------------------------------------- the log */

static int tag_is(const char *s, unsigned n, const char *name)
{
    unsigned i = 0;

    while (i < n && name[i] && (s[i] & ~0x20) == (name[i] & ~0x20))
        i++;
    return i == n && !name[i];
}

int launch_adif_ok(const char *s, unsigned n)
{
    unsigned i = 0;
    int call = 0, date = 0;

    if (!printable(s, n))
        return 0;
    while (i < n) {
        unsigned name, nn, len = 0, digits = 0;

        if (s[i] == ' ') {
            i++;
            continue;
        }
        if (s[i++] != '<')
            return 0;
        name = i;
        while (i < n && s[i] != ':' && s[i] != '>')
            i++;
        nn = i - name;
        if (i >= n || !nn)
            return 0;
        if (s[i] == '>')                /* no length: only the record's end */
            return tag_is(s + name, nn, "EOR") && i + 1 == n && call && date;
        for (i++; i < n && s[i] >= '0' && s[i] <= '9' && digits < 3; i++, digits++)
            len = len * 10 + (unsigned)(s[i] - '0');
        if (!digits || i >= n || s[i] != '>' || len > n - i - 1)
            return 0;
        i++;
        if (tag_is(s + name, nn, "CALL")) {
            if (call || len < 3 || len > 15)
                return 0;
            for (unsigned k = 0; k < len; k++)
                if (!((s[i + k] >= 'A' && s[i + k] <= 'Z') || (s[i + k] >= '0' && s[i + k] <= '9') || s[i + k] == '/'))
                    return 0;
            call = 1;
        } else if (tag_is(s + name, nn, "QSO_DATE")) {
            if (date || len != 8)
                return 0;
            for (unsigned k = 0; k < len; k++)
                if (s[i + k] < '0' || s[i + k] > '9')
                    return 0;
            date = 1;
        }
        i += len;
    }
    return 0;                           /* no <EOR> */
}

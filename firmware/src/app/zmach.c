/* The player for version 3 text adventures: see zmach.h. The numbers in
 * brackets are the standard's sections. */
#include "zmach.h"
#include "lib.h"

#define ZM_HEAD 64

static void zfail(struct zmach *z)
{
    z->state = ZM_ERROR;
}

/* ------------------------------------------------------------ memory */

static uint8_t rb(struct zmach *z, uint32_t a)
{
    if (a < z->size)
        return z->mem[a];
    zfail(z);
    return 0;
}

static uint16_t rw(struct zmach *z, uint32_t a)
{
    if (a + 1 < z->size)
        return (uint16_t)(z->mem[a] << 8 | z->mem[a + 1]);
    zfail(z);
    return 0;
}

static void wb(struct zmach *z, uint32_t a, unsigned v)
{
    if (a < z->dyn)
        z->mem[a] = (uint8_t)v;
    else
        zfail(z);
}

static void ww(struct zmach *z, uint32_t a, unsigned v)
{
    if (a + 1 < z->dyn) {
        z->mem[a] = (uint8_t)(v >> 8);
        z->mem[a + 1] = (uint8_t)v;
    } else {
        zfail(z);
    }
}

static uint8_t next(struct zmach *z)
{
    return rb(z, z->pc++);
}

static void push(struct zmach *z, unsigned v)
{
    if (z->sp < ZM_STACK)
        z->stack[z->sp++] = (uint16_t)v;
    else
        zfail(z);
}

static uint16_t pop(struct zmach *z)
{
    if (z->sp > z->call[z->depth].sp)
        return z->stack[--z->sp];
    zfail(z);
    return 0;
}

/* variables [4.2.2]: 0 the stack, 1..15 locals, 16.. globals; @in_place:
 * the stack's top read or written where it is [6.3.4] */
static uint16_t var_get(struct zmach *z, unsigned v, int in_place)
{
    if (!v) {
        uint16_t t = pop(z);

        if (in_place)
            push(z, t);
        return t;
    }
    if (v < 16) {
        if (v > z->call[z->depth].n) {
            zfail(z);
            return 0;
        }
        return z->call[z->depth].loc[v - 1];
    }
    return rw(z, z->glob + 2u * (v - 16));
}

static void var_set(struct zmach *z, unsigned v, unsigned x, int in_place)
{
    if (!v) {
        if (in_place)
            pop(z);
        push(z, x);
    } else if (v < 16) {
        if (v > z->call[z->depth].n)
            zfail(z);
        else
            z->call[z->depth].loc[v - 1] = (uint16_t)x;
    } else {
        ww(z, z->glob + 2u * (v - 16), x);
    }
}

/* ------------------------------------------------------------ text [3] */

static void zput(struct zmach *z, unsigned c)
{
    if (z->tab) {                       /* into memory [7.1.2.2] */
        wb(z, z->tab + 2u + z->tab_n, c == '\r' ? 13 : c);
        z->tab_n++;
        return;
    }
    if (z->quiet || (c != '\r' && (c < 32 || c > 126)) || z->out_n >= ZM_OUT)
        return;
    z->out[z->out_n++] = (char)c;
}

static void put_num(struct zmach *z, int v)
{
    char t[8];

    format(t, sizeof t, "%d", v);
    for (int i = 0; t[i]; i++)
        zput(z, (unsigned char)t[i]);
}

static const char A2[] = "\r0123456789.,!?_#'\"/\\-:()";     /* from Z-character 7 [3.5.3] */

/* the string at @a: where it ends */
static uint32_t put_text(struct zmach *z, uint32_t a, int abbr)
{
    int alpha = 0, wide = 0, code = 0, short_of = 0;
    uint16_t w;

    do {
        w = rw(z, a);
        a += 2;
        for (int k = 10; k >= 0; k -= 5) {
            int c = w >> k & 31;

            if (z->state == ZM_ERROR)
                return a;
            if (wide) {                 /* a character's two halves [3.4] */
                code = code << 5 | c;
                if (!--wide)
                    zput(z, code == 13 ? '\r' : (unsigned)code);
            } else if (short_of) {      /* an abbreviation [3.3] */
                if (!abbr)
                    put_text(z, 2u * rw(z, z->abbr + 2u * (32u * (unsigned)(short_of - 1) + (unsigned)c)), 1);
                short_of = 0;
            } else if (!c) {
                zput(z, ' ');
            } else if (c < 4) {
                short_of = c;
            } else if (c < 6) {
                alpha = c - 3;
                continue;               /* for the next character only */
            } else if (alpha == 2 && c == 6) {
                wide = 2;
                code = 0;
            } else {
                zput(z, alpha == 2 ? (unsigned char)A2[c - 7] : (unsigned)((alpha ? 'A' : 'a') + c - 6));
            }
            alpha = 0;
        }
    } while (!(w & 0x8000) && z->state != ZM_ERROR);
    return a;
}

/* ------------------------------------------------------------ objects [12] */

static uint32_t obj_at(struct zmach *z, unsigned o)
{
    if (!o || o > 255) {
        zfail(z);
        return 0;
    }
    return z->obj + 62u + 9u * (o - 1);
}

enum { PARENT = 4, SIBLING, CHILD };

static unsigned rel(struct zmach *z, unsigned o, int which)
{
    uint32_t a = o ? obj_at(z, o) : 0;

    return a ? rb(z, a + (unsigned)which) : 0;      /* nothing's is nothing */
}

static void rel_set(struct zmach *z, unsigned o, int which, unsigned v)
{
    uint32_t a = obj_at(z, o);

    if (a)
        wb(z, a + (unsigned)which, v);
}

static void take_out(struct zmach *z, unsigned o)
{
    unsigned p = rel(z, o, PARENT), c, next_one = rel(z, o, SIBLING);

    if (!p)
        return;
    c = rel(z, p, CHILD);
    if (c == o) {
        rel_set(z, p, CHILD, next_one);
    } else {
        for (int n = 0; c && rel(z, c, SIBLING) != o; n++) {
            if (n > 255) {
                zfail(z);
                return;
            }
            c = rel(z, c, SIBLING);
        }
        if (c)
            rel_set(z, c, SIBLING, next_one);
    }
    rel_set(z, o, PARENT, 0);
    rel_set(z, o, SIBLING, 0);
}

/* the first property's size byte */
static uint32_t props(struct zmach *z, unsigned o)
{
    uint32_t a = obj_at(z, o);

    if (!a)
        return 0;
    a = rw(z, a + 7);
    return a + 1 + 2u * rb(z, a);
}

/* property @p of @o: its data and *@len; 0 none */
static uint32_t prop(struct zmach *z, unsigned o, unsigned p, unsigned *len)
{
    uint32_t a = props(z, o);
    unsigned s;

    while (z->state != ZM_ERROR && a && (s = rb(z, a))) {
        *len = (s >> 5) + 1;
        if ((s & 31) == p)
            return a + 1;
        if ((s & 31) < p)
            break;                      /* they go down */
        a += 1 + *len;
    }
    return 0;
}

/* ------------------------------------------------------------ calls */

static void give_back(struct zmach *z, unsigned v)
{
    struct zm_call *c = &z->call[z->depth];

    if (!z->depth) {
        zfail(z);
        return;
    }
    z->sp = c->sp;
    z->pc = c->pc;
    z->depth--;
    var_set(z, c->store, v, 0);
}

static void branch(struct zmach *z, int is)
{
    unsigned b = next(z);
    int to = b & 63;

    if (!(b & 64)) {
        to = to << 8 | next(z);
        if (to & 0x2000)
            to -= 0x4000;
    }
    if (!is != !(b & 128))
        return;
    if (to == 0 || to == 1)
        give_back(z, (unsigned)to);
    else
        z->pc += (uint32_t)(to - 2);
}

static void call(struct zmach *z, const uint16_t *v, int n)
{
    unsigned store = next(z);
    struct zm_call *c;
    uint32_t a = 2u * v[0];

    if (!a) {
        var_set(z, store, 0, 0);
        return;
    }
    if (z->depth + 1 >= ZM_CALLS || rb(z, a) > 15) {
        zfail(z);
        return;
    }
    c = &z->call[++z->depth];
    c->pc = z->pc;
    c->sp = z->sp;
    c->store = (uint8_t)store;
    c->n = rb(z, a);
    memset(c->loc, 0, sizeof c->loc);
    for (int i = 0; i < c->n; i++)
        c->loc[i] = i + 1 < n ? v[i + 1] : rw(z, a + 1 + 2u * (unsigned)i);
    z->pc = a + 1 + 2u * c->n;
}

static unsigned zrnd(struct zmach *z, int max)
{
    if (max <= 0) {
        z->rnd_max = (uint16_t)-max;
        z->rnd_n = 0;
        return 0;
    }
    if (z->rnd_max) {
        z->rnd_n = (uint16_t)(z->rnd_n % z->rnd_max + 1);
        return (unsigned)((z->rnd_n - 1) % max + 1);
    }
    z->rnd ^= z->rnd << 13;
    z->rnd ^= z->rnd >> 17;
    z->rnd ^= z->rnd << 5;
    return (z->rnd >> 8) % (unsigned)max + 1;
}

/* ------------------------------------------------------------ the line typed [13], [15 sread] */

static int is_sep(struct zmach *z, char c)
{
    int n = rb(z, z->dict);

    for (int i = 0; i < n; i++)
        if (rb(z, z->dict + 1u + (unsigned)i) == (unsigned char)c)
            return 1;
    return 0;
}

/* @n letters as the dictionary has them: 6 Z-characters, 4 bytes */
static uint32_t packed(const char *s, int n)
{
    uint8_t c[8];
    int k = 0;

    for (int i = 0; i < n && k < 6; i++) {
        if (s[i] >= 'a' && s[i] <= 'z') {
            c[k++] = (uint8_t)(s[i] - 'a' + 6);
        } else {
            int j = 1;

            while (A2[j] && A2[j] != s[i])
                j++;
            c[k++] = 5;
            if (A2[j]) {
                if (k < 6)
                    c[k++] = (uint8_t)(j + 7);
            } else {
                if (k < 6)
                    c[k++] = 6;
                if (k < 6)
                    c[k++] = (uint8_t)((unsigned char)s[i] >> 5);
                if (k < 6)
                    c[k++] = (uint8_t)(s[i] & 31);
            }
        }
    }
    while (k < 6)
        c[k++] = 5;
    return (uint32_t)(c[0] << 10 | c[1] << 5 | c[2]) << 16 | 0x8000u | (uint32_t)(c[3] << 10 | c[4] << 5 | c[5]);
}

static unsigned look_up(struct zmach *z, const char *s, int n)
{
    uint32_t want = packed(s, n), a = z->dict + 1u + rb(z, z->dict);
    unsigned len = rb(z, a), count = rw(z, a + 1);

    a += 3;
    if (len < 4 || count & 0x8000)
        return 0;
    for (unsigned lo = 0, hi = count; lo < hi && z->state != ZM_ERROR;) {
        unsigned mid = (lo + hi) / 2;
        uint32_t at = a + mid * len, v = (uint32_t)rw(z, at) << 16 | rw(z, at + 2);

        if (v == want)
            return (unsigned)at;
        if (v < want)
            lo = mid + 1;
        else
            hi = mid;
    }
    return 0;
}

void zm_line(struct zmach *z, const char *line)
{
    char t[128];
    int n = 0, max, words = 0, room;

    if (z->state != ZM_READ)
        return;
    z->state = ZM_RUN;
    max = rb(z, z->text) - 1;
    if (max > (int)sizeof t - 1)
        max = (int)sizeof t - 1;
    for (; *line && n < max; line++) {
        char c = *line;

        if (c < ' ' || c > '~')
            continue;
        t[n] = c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
        wb(z, z->text + 1u + (unsigned)n, (unsigned char)t[n]);
        n++;
    }
    wb(z, z->text + 1u + (unsigned)n, 0);
    room = rb(z, z->parse);
    for (int i = 0; i < n && words < room;) {
        int k = i;
        uint32_t at = z->parse + 2u + 4u * (unsigned)words;

        if (t[i] == ' ') {
            i++;
            continue;
        }
        if (is_sep(z, t[i]))
            k++;
        else
            while (k < n && t[k] != ' ' && !is_sep(z, t[k]))
                k++;
        ww(z, at, look_up(z, t + i, k - i));
        wb(z, at + 2, (unsigned)(k - i));
        wb(z, at + 3, (unsigned)(i + 1));
        words++;
        i = k;
    }
    wb(z, z->parse + 1u, (unsigned)words);
}

/* ------------------------------------------------------------ the instructions [14], [15] */

static void two(struct zmach *z, int op, const uint16_t *v, int n)
{
    int a = (int16_t)v[0], b = (int16_t)v[1], r = 0;
    unsigned len;
    uint32_t p;

    if (n < 2 && op != 1) {
        zfail(z);
        return;
    }
    switch (op) {
    case 1:
        for (int i = 1; i < n; i++)
            r |= v[0] == v[i];
        branch(z, r);
        return;
    case 2: branch(z, a < b); return;
    case 3: branch(z, a > b); return;
    case 4:
    case 5:
        r = (int16_t)(var_get(z, v[0] & 255, 1) + (op == 5 ? 1 : -1));
        var_set(z, v[0] & 255, (unsigned)r, 1);
        branch(z, op == 5 ? r > b : r < b);
        return;
    case 6: branch(z, rel(z, v[0], PARENT) == v[1]); return;
    case 7: branch(z, (v[0] & v[1]) == v[1]); return;
    case 8: r = v[0] | v[1]; break;
    case 9: r = v[0] & v[1]; break;
    case 10:
    case 11:
    case 12:
        if (v[1] > 31) {
            zfail(z);
            return;
        }
        if (!v[0]) {                    /* nothing's attributes: none */
            if (op == 10)
                branch(z, 0);
            return;
        }
        p = obj_at(z, v[0]) + v[1] / 8u;
        r = 0x80 >> (v[1] & 7);
        if (op == 10)
            branch(z, rb(z, p) & r);
        else
            wb(z, p, op == 11 ? rb(z, p) | (unsigned)r : rb(z, p) & ~(unsigned)r);
        return;
    case 13: var_set(z, v[0] & 255, v[1], 1); return;
    case 14:
        take_out(z, v[0]);
        rel_set(z, v[0], PARENT, v[1]);
        rel_set(z, v[0], SIBLING, rel(z, v[1], CHILD));
        rel_set(z, v[1], CHILD, v[0]);
        return;
    case 15: r = rw(z, (uint16_t)(v[0] + 2u * v[1])); break;
    case 16: r = rb(z, (uint16_t)(v[0] + v[1])); break;
    case 17:
        if ((p = prop(z, v[0], v[1], &len)))
            r = len == 1 ? rb(z, p) : rw(z, p);
        else if (v[1] >= 1 && v[1] <= 31)
            r = rw(z, z->obj + 2u * (v[1] - 1u));
        else
            zfail(z);
        break;
    case 18: r = v[0] ? (int)prop(z, v[0], v[1], &len) : 0; break;
    case 19:
        if (!v[1])
            p = props(z, v[0]);
        else if ((p = prop(z, v[0], v[1], &len)))
            p += len;
        else
            zfail(z);
        if (z->state != ZM_ERROR)
            r = rb(z, p) & 31;
        break;
    case 20: r = a + b; break;
    case 21: r = a - b; break;
    case 22: r = a * b; break;
    case 23:
    case 24:
        if (!b) {
            zfail(z);
            return;
        }
        r = op == 23 ? a / b : a % b;
        break;
    default: zfail(z); return;
    }
    var_set(z, next(z), (unsigned)r & 0xFFFF, 0);
}

static void one(struct zmach *z, int op, unsigned v)
{
    unsigned r;

    switch (op) {
    case 0: branch(z, !v); break;
    case 1:
    case 2:
        r = rel(z, v, op == 1 ? SIBLING : CHILD);
        var_set(z, next(z), r, 0);
        branch(z, r != 0);
        break;
    case 3: var_set(z, next(z), rel(z, v, PARENT), 0); break;
    case 4: var_set(z, next(z), v ? (rb(z, v - 1) >> 5) + 1u : 0, 0); break;
    case 5: var_set(z, v & 255, var_get(z, v & 255, 1) + 1u, 1); break;
    case 6: var_set(z, v & 255, var_get(z, v & 255, 1) - 1u, 1); break;
    case 7: put_text(z, v, 0); break;
    case 9: take_out(z, v); break;
    case 10:
        if (v)
            put_text(z, rw(z, obj_at(z, v) + 7) + 1u, 0);
        break;
    case 11: give_back(z, v); break;
    case 12: z->pc += (uint32_t)((int16_t)v - 2); break;
    case 13: put_text(z, 2u * v, 0); break;
    case 14: r = var_get(z, v & 255, 1); var_set(z, next(z), r, 0); break;
    case 15: var_set(z, next(z), ~v & 0xFFFF, 0); break;
    default: zfail(z); break;
    }
}

static void none(struct zmach *z, int op)
{
    switch (op) {
    case 0: give_back(z, 1); break;
    case 1: give_back(z, 0); break;
    case 2: z->pc = put_text(z, z->pc, 0); break;
    case 3: put_text(z, z->pc, 0); zput(z, '\r'); give_back(z, 1); break;
    case 4: break;
    case 5: z->state = ZM_SAVE; break;          /* zm_result does the branch */
    case 6: z->state = ZM_RESTORE; break;
    case 7: zm_restart(z); break;
    case 8: give_back(z, pop(z)); break;
    case 9: pop(z); break;
    case 10: z->state = ZM_QUIT; break;
    case 11: zput(z, '\r'); break;
    case 12: break;                             /* the status line: not shown */
    case 13: branch(z, z->sum_ok); break;
    default: zfail(z); break;
    }
}

static void many(struct zmach *z, int op, const uint16_t *v, int n)
{
    static const uint8_t need[] = { 1, 3, 3, 3, 2, 1, 1, 1, 1, 1, 0, 0 };
    unsigned len;
    uint32_t p;

    if (op < (int)sizeof need && n < need[op]) {
        zfail(z);
        return;
    }
    switch (op) {
    case 0: call(z, v, n); break;
    case 1: ww(z, (uint16_t)(v[0] + 2u * v[1]), v[2]); break;
    case 2: wb(z, (uint16_t)(v[0] + v[1]), v[2]); break;
    case 3:
        if (!(p = prop(z, v[0], v[1], &len)))
            zfail(z);
        else if (len == 1)
            wb(z, p, v[2]);
        else
            ww(z, p, v[2]);
        break;
    case 4:
        z->text = v[0];
        z->parse = v[1];
        z->state = ZM_READ;
        break;
    case 5: zput(z, v[0] == 13 ? '\r' : v[0]); break;
    case 6: put_num(z, (int16_t)v[0]); break;
    case 7: { unsigned r = zrnd(z, (int16_t)v[0]); var_set(z, next(z), r, 0); break; }
    case 8: push(z, v[0]); break;
    case 9: { unsigned r = pop(z); var_set(z, v[0] & 255, r, 1); break; }
    case 10:                            /* windows, streams we have not, sounds: nothing */
    case 11:
    case 20:
    case 21: break;
    case 19:
        if (n && v[0] == 1) {
            z->quiet = 0;
        } else if (n && (int16_t)v[0] == -1) {
            z->quiet = 1;
        } else if (n > 1 && v[0] == 3) {
            z->tab = v[1];
            z->tab_n = 0;
        } else if (n && (int16_t)v[0] == -3 && z->tab) {
            ww(z, z->tab, z->tab_n);
            z->tab = 0;
        }
        break;
    default: zfail(z); break;
    }
}

static void step(struct zmach *z)
{
    uint16_t v[4] = { 0, 0, 0, 0 };
    unsigned op = next(z), types;
    int n = 0;

    if (op < 0x80) {                    /* two operands, small ones or variables [4.3] */
        types = (op & 0x40 ? 0x80u : 0x40u) | (op & 0x20 ? 0x20u : 0x10u) | 0x0Fu;
    } else if (op < 0xC0) {
        types = (op << 2 & 0xC0) | 0x3Fu;
    } else {
        types = next(z);
    }
    for (int k = 6; k >= 0 && (types >> k & 3) != 3; k -= 2) {      /* [4.2] */
        switch (types >> k & 3) {
        case 0: v[n] = rw(z, z->pc); z->pc += 2; break;
        case 1: v[n] = next(z); break;
        default: v[n] = var_get(z, next(z), 0); break;
        }
        n++;
    }
    if (z->state == ZM_ERROR)
        return;
    if (op < 0x80 || (op >= 0xC0 && op < 0xE0))
        two(z, (int)(op & 31), v, n);
    else if (op >= 0xE0)
        many(z, (int)(op & 31), v, n);
    else if (n)
        one(z, (int)(op & 15), v[0]);
    else
        none(z, (int)(op & 15));
}

int zm_run(struct zmach *z, int steps)
{
    while (steps-- > 0 && z->state == ZM_RUN && z->out_n <= ZM_OUT_GO)
        step(z);
    return z->state;
}

void zm_result(struct zmach *z, int ok)
{
    if (z->state != ZM_SAVE && z->state != ZM_RESTORE)
        return;
    z->state = ZM_RUN;
    branch(z, ok);
}

int zm_take(struct zmach *z, char *to, int size)
{
    int n = z->out_n < size ? z->out_n : size;

    if (n <= 0)
        return 0;
    memcpy(to, z->out, (unsigned)n);
    memmove(z->out, z->out + n, (unsigned)(z->out_n - n));
    z->out_n -= n;
    return n;
}

/* ------------------------------------------------------------ beginning */

static unsigned w_at(const uint8_t *m, int a)
{
    return (unsigned)(m[a] << 8 | m[a + 1]);
}

uint32_t zm_dyn_size(const uint8_t *m, uint32_t size)
{
    uint32_t dyn;

    if (size < 512 || size > ZM_SIZE_MAX || m[0] != 3)
        return 0;
    dyn = w_at(m, 14);
    return dyn >= ZM_HEAD && dyn < size && dyn <= ZM_DYN_MAX && 2u * w_at(m, 26) <= size ? dyn : 0;
}

/* the start's state; the screen's text waiting stays */
void zm_restart(struct zmach *z)
{
    memcpy(z->mem, z->orig, z->dyn);
    z->mem[1] = (uint8_t)((z->mem[1] & 0x8F) | 0x10);       /* no status line, no windows [11.1] */
    z->pc = w_at(z->mem, 6);
    z->sp = z->depth = 0;
    memset(&z->call[0], 0, sizeof z->call[0]);
    z->tab = z->quiet = 0;
    z->state = ZM_RUN;
}

int zm_open(struct zmach *z, uint8_t *mem, uint32_t size, uint8_t *orig, uint32_t seed)
{
    uint32_t dyn = zm_dyn_size(mem, size), len;
    unsigned sum = 0;

    if (!dyn)
        return -1;
    memset(z, 0, sizeof *z);
    z->mem = mem;
    z->orig = orig;
    z->size = size;
    z->dyn = dyn;
    z->dict = (uint16_t)w_at(mem, 8);
    z->obj = (uint16_t)w_at(mem, 10);
    z->glob = (uint16_t)w_at(mem, 12);
    z->abbr = (uint16_t)w_at(mem, 24);
    z->rnd = seed ? seed : 1;
    len = 2u * w_at(mem, 26);
    for (uint32_t a = ZM_HEAD; a < len; a++)
        sum += mem[a];
    z->sum_ok = (sum & 0xFFFF) == w_at(mem, 28);
    memcpy(orig, mem, dyn);
    zm_restart(z);
    return 0;
}

/* ------------------------------------------------------------ a game kept */

/* "SBZ1", the story's release, serial and checksum, how it stood, then
 * the stack, the calls, and its memory as it differs from the file's (a 0
 * and a count: so many more bytes the same), and a CRC-32 of it all */
struct w { uint8_t *p; uint32_t n, room; };

static void w1(struct w *o, unsigned v)
{
    if (o->n < o->room)
        o->p[o->n] = (uint8_t)v;
    o->n++;
}
static void w2(struct w *o, unsigned v) { w1(o, v >> 8); w1(o, v); }

static uint32_t crc(const uint8_t *p, uint32_t n)
{
    uint32_t c = ~0u;

    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++)
            c = c >> 1 ^ (c & 1 ? 0xEDB88320u : 0);
    }
    return ~c;
}

int zm_state_put(const struct zmach *z, uint8_t *to, uint32_t room)
{
    struct w o = { to, 0, room };
    uint32_t c;

    if (z->state != ZM_READ && z->state != ZM_SAVE)
        return -1;
    for (int i = 0; i < 4; i++)
        w1(&o, (unsigned char)"SBZ1"[i]);
    w2(&o, w_at(z->orig, 2));
    for (int i = 0; i < 6; i++)
        w1(&o, z->orig[18 + i]);
    w2(&o, w_at(z->orig, 28));
    w1(&o, z->state);
    w2(&o, z->pc >> 16);
    w2(&o, z->pc);
    w2(&o, z->text);
    w2(&o, z->parse);
    w2(&o, z->sp);
    w2(&o, z->depth);
    for (int i = 0; i < z->sp; i++)
        w2(&o, z->stack[i]);
    for (int i = 0; i <= z->depth; i++) {
        const struct zm_call *k = &z->call[i];

        w2(&o, k->pc >> 16);
        w2(&o, k->pc);
        w2(&o, k->sp);
        w1(&o, k->store);
        w1(&o, k->n);
        for (int j = 0; j < k->n; j++)
            w2(&o, k->loc[j]);
    }
    for (uint32_t a = 0; a < z->dyn; a++) {
        unsigned d = z->mem[a] ^ z->orig[a], more = 0;

        w1(&o, d);
        if (d)
            continue;
        while (more < 255 && a + 1 < z->dyn && z->mem[a + 1] == z->orig[a + 1])
            more++, a++;
        w1(&o, more);
    }
    if (o.n + 4 > room)
        return -1;
    c = crc(to, o.n);
    w2(&o, c >> 16);
    w2(&o, c);
    return (int)o.n;
}

struct r { const uint8_t *p; uint32_t n, at; int bad; };

static unsigned r1(struct r *i)
{
    if (i->at < i->n)
        return i->p[i->at++];
    i->bad = 1;
    return 0;
}
static unsigned r2(struct r *i) { unsigned h = r1(i); return h << 8 | r1(i); }

/* twice: once to look (@do_it 0), once to take it */
static int get(struct zmach *z, struct r i, int do_it)
{
    uint32_t pc, a;
    unsigned st, text, parse, sp, depth, below = 0;

    for (int k = 0; k < 4; k++)
        i.bad |= r1(&i) != (unsigned char)"SBZ1"[k];
    i.bad |= r2(&i) != w_at(z->orig, 2);
    for (int k = 0; k < 6; k++)
        i.bad |= r1(&i) != z->orig[18 + k];
    i.bad |= r2(&i) != w_at(z->orig, 28);
    st = r1(&i);
    pc = r2(&i) << 16;
    pc |= r2(&i);
    text = r2(&i);
    parse = r2(&i);
    sp = r2(&i);
    depth = r2(&i);
    if (i.bad || (st != ZM_READ && st != ZM_SAVE) || pc >= z->size || sp > ZM_STACK || depth >= ZM_CALLS)
        return -1;
    if (do_it) {
        z->pc = pc;
        z->text = (uint16_t)text;
        z->parse = (uint16_t)parse;
        z->sp = (uint16_t)sp;
        z->depth = (uint16_t)depth;
        z->state = (uint8_t)st;
        z->tab = z->quiet = 0;
    }
    for (unsigned k = 0; k < sp; k++) {
        unsigned v = r2(&i);

        if (do_it)
            z->stack[k] = (uint16_t)v;
    }
    for (unsigned k = 0; k <= depth; k++) {
        struct zm_call c;

        memset(&c, 0, sizeof c);
        c.pc = r2(&i) << 16;
        c.pc |= r2(&i);
        c.sp = (uint16_t)r2(&i);
        c.store = (uint8_t)r1(&i);
        c.n = (uint8_t)r1(&i);
        if (c.pc >= z->size || c.sp < below || c.sp > sp || c.n > 15)
            return -1;
        below = c.sp;
        for (int j = 0; j < c.n; j++)
            c.loc[j] = (uint16_t)r2(&i);
        if (do_it)
            z->call[k] = c;
    }
    for (a = 0; a < z->dyn && !i.bad;) {
        unsigned d = r1(&i), n = d ? 1 : r1(&i) + 1;

        if (a + n > z->dyn)
            return -1;
        for (; n--; a++)
            if (do_it)
                z->mem[a] = (uint8_t)(z->orig[a] ^ d);
    }
    return i.bad || i.at != i.n ? -1 : 0;
}

int zm_state_get(struct zmach *z, const uint8_t *from, uint32_t n)
{
    struct r i = { from, n - 4, 0, 0 };

    if (n < 40 || crc(from, n - 4) != ((uint32_t)w_at(from + n - 4, 0) << 16 | w_at(from + n - 4, 2)))
        return -1;
    if (get(z, i, 0))
        return -1;
    return get(z, i, 1);
}

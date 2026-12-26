/* POTA / SOTA spot lists: see pota_spot.h. A small JSON reader of its
 * own: one pass, no recursion, no allocation, every step bounded by the
 * text's length, so any bytes at all end it (tests/test_pota_spot.c
 * feeds it fuzz). */
#include <stdint.h>
#include "lib.h"
#include "pota_spot.h"
#include "radio.h"
#include "civil.h"

#define DEPTH_MAX 32                    /* nesting skipped at most */

struct rd {
    const char *s;
    int n, i, bad;
};

static void ws(struct rd *r)
{
    while (r->i < r->n && (r->s[r->i] == ' ' || r->s[r->i] == '\t' || r->s[r->i] == '\r' ||
                           r->s[r->i] == '\n'))
        r->i++;
}

static int peek(struct rd *r)
{
    ws(r);
    return r->i < r->n ? (unsigned char)r->s[r->i] : -1;
}

static int take(struct rd *r, int c)
{
    if (peek(r) != c) {
        r->bad = 1;
        return 0;
    }
    r->i++;
    return 1;
}

static int hex(int c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
           : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/* a string at r->i (its opening quote), into @out (@size bytes, cut to
 * fit; non-ASCII as '?'); @out may be 0 to skip it */
static void string(struct rd *r, char *out, int size)
{
    int k = 0;

    if (!take(r, '"'))
        return;
    while (r->i < r->n) {
        int c = (unsigned char)r->s[r->i++];

        if (c == '"') {
            if (out)
                out[k] = 0;
            return;
        }
        if (c == '\\') {
            if (r->i >= r->n)
                break;
            c = (unsigned char)r->s[r->i++];
            switch (c) {
            case 'n': case 'r': case 't': case 'b': case 'f':
                c = ' ';
                break;
            case 'u':
                if (r->i + 4 > r->n || hex(r->s[r->i]) < 0 || hex(r->s[r->i + 1]) < 0 ||
                    hex(r->s[r->i + 2]) < 0 || hex(r->s[r->i + 3]) < 0) {
                    r->bad = 1;
                    return;
                }
                c = hex(r->s[r->i]) << 12 | hex(r->s[r->i + 1]) << 8 | hex(r->s[r->i + 2]) << 4 |
                    hex(r->s[r->i + 3]);
                r->i += 4;
                if (c < 0x20 || c > 0x7E)
                    c = '?';
                break;
            case '"': case '\\': case '/':
                break;
            default:
                r->bad = 1;
                return;
            }
        } else if (c < 0x20) {
            r->bad = 1;
            return;
        } else if (c > 0x7E) {
            c = '?';
        }
        if (out && k < size - 1)
            out[k++] = (char)c;
    }
    r->bad = 1;                         /* no closing quote */
}

/* a number, true, false or null, as its text into @out (null: "") */
static void scalar(struct rd *r, char *out, int size)
{
    int start = r->i, k = 0;

    while (r->i < r->n) {
        int c = (unsigned char)r->s[r->i];

        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' ||
              c == '-' || c == '+'))
            break;
        r->i++;
    }
    if (r->i == start) {
        r->bad = 1;
        return;
    }
    if (!out)
        return;
    if (r->i - start == 4 && !memcmp(r->s + start, "null", 4)) {
        out[0] = 0;
        return;
    }
    for (int j = start; j < r->i && k < size - 1; j++)
        out[k++] = r->s[j];
    out[k] = 0;
}

/* any value, not kept: objects and arrays by their brackets */
static void skip(struct rd *r)
{
    int depth = 0;

    do {
        int c = peek(r);

        if (c < 0) {
            r->bad = 1;
            return;
        }
        if (c == '"') {
            string(r, 0, 0);
        } else if (c == '{' || c == '[') {
            if (++depth > DEPTH_MAX) {
                r->bad = 1;
                return;
            }
            r->i++;
        } else if (c == '}' || c == ']') {
            if (!depth) {
                r->bad = 1;
                return;
            }
            depth--;
            r->i++;
        } else if (c == ',' || c == ':') {
            if (!depth) {
                r->bad = 1;
                return;
            }
            r->i++;
        } else {
            scalar(r, 0, 0);
        }
    } while (depth && !r->bad);
}

/* a value kept as text, if it is a string, number or null; else skipped */
static void value(struct rd *r, char *out, int size)
{
    int c = peek(r);

    out[0] = 0;
    if (c == '"')
        string(r, out, size);
    else if (c == '{' || c == '[')
        skip(r);
    else
        scalar(r, out, size);
}

static int sp_digit(int c)
{
    return c >= '0' && c <= '9';
}

static int num(const char *s, int k)
{
    int v = 0;

    for (int i = 0; i < k; i++) {
        if (!sp_digit(s[i]))
            return -1;
        v = v * 10 + s[i] - '0';
    }
    return v;
}

int64_t pota_spot_time(const char *s, int n)
{
    int y, mo, d, h, mi, se, i = 19;

    if (n < 19 || s[4] != '-' || s[7] != '-' || (s[10] != 'T' && s[10] != ' ') || s[13] != ':' ||
        s[16] != ':')
        return -1;
    y = num(s, 4), mo = num(s + 5, 2), d = num(s + 8, 2);
    h = num(s + 11, 2), mi = num(s + 14, 2), se = num(s + 17, 2);
    if (y < 1970 || y > 2999 || mo < 1 || mo > 12 || d < 1 || d > 31 || h < 0 || h > 23 || mi < 0 ||
        mi > 59 || se < 0 || se > 60)
        return -1;
    if (i < n && s[i] == '.')
        for (i++; i < n && sp_digit(s[i]); i++)
            ;
    if (i < n && s[i] == 'Z')
        i++;
    if (i != n)
        return -1;
    return sat_days_from_civil(y, mo, d) * 86400 + h * 3600 + mi * 60 + se;
}

static int sp_up(int c)
{
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

/* a call as spots give it: letters, digits and '/', in capitals */
static int call_of(char *out, const char *in)
{
    int k = 0, digit = 0, letter = 0;

    for (; in[k]; k++) {
        int c = sp_up((unsigned char)in[k]);

        if (k >= POTA_CALL_MAX || !((c >= 'A' && c <= 'Z') || sp_digit(c) || c == '/'))
            return 0;
        digit |= sp_digit(c);
        letter |= c >= 'A' && c <= 'Z';
        out[k] = (char)c;
    }
    out[k] = 0;
    return k >= 3 && digit && letter;
}

/* @sp kept in @out, newest first, the oldest dropped when full */
static void keep(struct pota_spots *out, const struct pota_spot *sp)
{
    int at = 0;

    while (at < out->n && out->s[at].t >= sp->t)
        at++;
    if (at >= POTA_SPOTS_N)
        return;
    if (out->n < POTA_SPOTS_N)
        out->n++;
    memmove(&out->s[at + 1], &out->s[at], (out->n - 1 - at) * sizeof out->s[0]);
    out->s[at] = *sp;
}

int pota_spot_parse(int prog, const char *text, int len, struct pota_spots *out)
{
    struct rd r = { text, len, 0, 0 };

    memset(out, 0, sizeof *out);
    if (!text || len <= 0 || (prog != POTA_PROG_POTA && prog != POTA_PROG_SOTA)) {
        out->bad = 1;
        return 0;
    }
    if (!take(&r, '['))
        goto done;
    if (peek(&r) == ']')
        goto done;
    for (;;) {
        char key[24], call[24], ref[24], assoc[12], summit[12], freq[24], mode[16], when[40], loc[24], v[40];
        struct pota_spot sp;

        call[0] = ref[0] = assoc[0] = summit[0] = freq[0] = mode[0] = when[0] = loc[0] = 0;
        if (!take(&r, '{'))
            break;
        if (peek(&r) != '}') {
            for (;;) {
                string(&r, key, sizeof key);
                if (r.bad || !take(&r, ':'))
                    break;
                value(&r, v, sizeof v);
                if (r.bad)
                    break;
#define KEY(name, dest) else if (!strcmp(key, name)) memcpy(dest, v, sizeof dest - 1), dest[sizeof dest - 1] = 0
                if (0) {
                }
                KEY(prog == POTA_PROG_POTA ? "activator" : "activatorCallsign", call);
                KEY("reference", ref);
                KEY("associationCode", assoc);
                KEY("summitCode", summit);
                KEY("frequency", freq);
                KEY("mode", mode);
                KEY("locationDesc", loc);
                KEY(prog == POTA_PROG_POTA ? "spotTime" : "timeStamp", when);
#undef KEY
                if (peek(&r) == ',') {
                    r.i++;
                    continue;
                }
                break;
            }
            if (r.bad)
                break;
        }
        if (!take(&r, '}'))
            break;
        memset(&sp, 0, sizeof sp);
        sp.prog = (uint8_t)prog;
        if (prog == POTA_PROG_SOTA) {
            char both[24];

            format(both, sizeof both, "%s/%s", assoc, summit);
            pota_ref_valid(prog, both, sp.ref);
        } else {
            pota_ref_valid(prog, ref, sp.ref);
        }
        sp.hz = pota_hz(freq, (int)strlen(freq), prog == POTA_PROG_POTA ? 1000 : 1000000);
        for (int k = 0; mode[k] && k < POTA_MODE_MAX; k++)
            sp.mode[k] = (char)sp_up((unsigned char)mode[k]);
        if (prog == POTA_PROG_POTA && !memcmp(loc, "US-", 3) && strlen(loc) == 5)
            memcpy(sp.state, loc + 3, 3);
        sp.t = pota_spot_time(when, (int)strlen(when));
        if (sp.t < 0)
            sp.t = 0;
        if (call_of(sp.call, call) && sp.ref[0] && sp.hz)
            keep(out, &sp);
        if (peek(&r) == ',') {
            r.i++;
            continue;
        }
        take(&r, ']');
        break;
    }
done:
    out->bad = r.bad;
    return out->n;
}

void pota_spot_age(char *out, int size, const struct pota_spot *s, int64_t now)
{
    int64_t a;

    if (!s->t || now <= 0) {
        format(out, size, "--");
        return;
    }
    a = (now - s->t) / 60;
    if (a < 0)
        a = 0;
    if (a < 60)
        format(out, size, "%dm", (int)a);
    else if (a < 24 * 60)
        format(out, size, "%dh%02d", (int)(a / 60), (int)(a % 60));
    else
        format(out, size, "%dd", (int)(a / (24 * 60)));
}

static int is(const char *a, const char *b)
{
    return !strcmp(a, b);
}

int pota_spot_tune(const struct pota_spot *s, uint32_t *hz, int *mode)
{
    const char *m = s->mode;

    *hz = 0;
    *mode = -1;
    if (s->hz < 30000 || s->hz > 470000000)
        return -1;
    *hz = s->hz;
    if (is(m, "CW"))
        *mode = RADIO_CW;
    else if (is(m, "SSB") || is(m, "PHONE"))
        *mode = s->hz < 10000000 ? RADIO_LSB : RADIO_USB;
    else if (is(m, "USB"))
        *mode = RADIO_USB;
    else if (is(m, "LSB"))
        *mode = RADIO_LSB;
    else if (is(m, "FM"))
        *mode = RADIO_FM;
    else if (is(m, "RTTY"))
        *mode = RADIO_RTTY;
    else if (is(m, "AM"))
        *mode = RADIO_AM;
    else if (is(m, "FT8") || is(m, "FT4") || is(m, "DATA") || is(m, "PSK") ||
             is(m, "PSK31") || is(m, "JS8") || is(m, "DIGI") || is(m, "OLIVIA"))
        *mode = RADIO_USB;
    return 0;
}

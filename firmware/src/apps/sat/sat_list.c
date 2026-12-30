/* The satellites from the card's files: see sat_list.h */
#include <string.h>
#include "sat_list.h"

static const char *const mode_names[] = { "", "FM", "USB", "LSB", "CW", "AM" };

const char *sat_list_mode_name(int mode)
{
    return mode > 0 && mode < (int)(sizeof mode_names / sizeof mode_names[0]) ? mode_names[mode] : "";
}

static int is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* the next word of l[*i .. n): its start and length (0 at the end) */
static int word(const char *l, int n, int *i, int *len)
{
    int s;

    while (*i < n && is_space(l[*i]))
        (*i)++;
    s = *i;
    while (*i < n && !is_space(l[*i]))
        (*i)++;
    *len = *i - s;
    return s;
}

static int upper(char c)
{
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

/* @len characters at @s as a number with up to @max decimals, times 10^@max;
 * -1 not one */
static int64_t up_number(const char *s, int len, int max)
{
    int64_t v = 0;
    int dec = -1, any = 0;

    if (len < 1 || len > 12)
        return -1;
    for (int k = 0; k < len; k++) {
        if (s[k] == '.' && dec < 0) {
            dec = 0;
        } else if (s[k] >= '0' && s[k] <= '9' && dec < max) {
            v = v * 10 + (s[k] - '0');
            any = 1;
            if (dec >= 0)
                dec++;
        } else {
            return -1;
        }
    }
    for (dec = dec < 0 ? 0 : dec; dec < max; dec++)
        v *= 10;
    return any ? v : -1;
}

/* @w (@len characters) begins with @key, any case */
static int begins(const char *w, int len, const char *key)
{
    int k = 0;

    for (; key[k]; k++)
        if (k >= len || (w[k] >= 'A' && w[k] <= 'Z' ? w[k] + 32 : w[k]) != key[k])
            return 0;
    return 1;
}

/* where the uplink's words start: the word up=, else @n */
static int up_at(const char *l, int n)
{
    int i = 0, s, len;

    for (;;) {
        s = word(l, n, &i, &len);
        if (!len || l[s] == '#')
            return n;
        if (begins(l + s, len, "up="))
            return s;
    }
}

int sat_list_up(const char *l, int n, int mode, struct sat_up *up)
{
    struct sat_up u = { 0 };
    int i = up_at(l, n), s, len, linear = mode == SAT_MODE_USB || mode == SAT_MODE_LSB || mode == SAT_MODE_CW;
    int64_t v;

    memset(up, 0, sizeof *up);
    if (i == n)
        return 0;
    if (linear)
        u.half_hz = 10000;              /* pass= not said */
    else if (mode != SAT_MODE_FM)
        return -1;
    while (s = word(l, n, &i, &len), len) {
        const char *w = l + s;

        if (begins(w, len, "up=")) {
            v = up_number(w + 3, len - 3, 6);
            if (u.hz || v <= 0 || v > 4000000000ll)
                return -1;
            u.hz = (uint32_t)v;
        } else if (!linear && (begins(w, len, "tone=") || begins(w, len, "arm="))) {
            int k = w[0] == 't' || w[0] == 'T' ? 5 : 4;

            v = up_number(w + k, len - k, 1);
            if (v < 670 || v > 2541)
                return -1;
            *(k == 5 ? &u.tone : &u.arm) = (uint16_t)v;
        } else if (linear && len == 3 && begins(w, len, "inv")) {
            u.inv = 1;
        } else if (linear && begins(w, len, "pass=")) {
            v = up_number(w + 5, len - 5, 3);
            if (v < 1000 || v > 200000)
                return -1;
            u.half_hz = (uint32_t)v / 2;
        } else {
            return -1;                  /* never guessed at: a wrong uplink is a wrong frequency */
        }
    }
    *up = u;
    return 1;
}

int sat_list_line(const char *l, int n, uint32_t *catalog, uint32_t *down_hz, int *mode, char *name)
{
    int i = 0, s, len, m = -1;
    uint64_t hz = 0;
    uint32_t cat = 0;
    int dec = -1;

    name[0] = 0;
    n = up_at(l, n);                    /* the uplink's words are not its name */
    s = word(l, n, &i, &len);
    if (!len || l[s] == '#')
        return 0;
    /* the catalogue number */
    if (len > 6)
        return -1;
    for (int k = 0; k < len; k++) {
        if (l[s + k] < '0' || l[s + k] > '9')
            return -1;
        cat = cat * 10 + (uint32_t)(l[s + k] - '0');
    }
    /* the downlink, MHz with up to 6 decimals */
    s = word(l, n, &i, &len);
    if (!len || len > 12)
        return -1;
    for (int k = 0; k < len; k++) {
        char c = l[s + k];

        if (c == '.' && dec < 0) {
            dec = 0;
        } else if (c >= '0' && c <= '9' && dec < 6) {
            hz = hz * 10 + (uint64_t)(c - '0');
            if (dec >= 0)
                dec++;
        } else {
            return -1;
        }
    }
    if (dec < 0)
        dec = 0;
    for (; dec < 6; dec++)
        hz *= 10;
    if (hz == 0 || hz > 4000000000ull)
        return -1;
    /* the mode */
    s = word(l, n, &i, &len);
    for (int k = 1; k < (int)(sizeof mode_names / sizeof mode_names[0]); k++) {
        int kl = (int)strlen(mode_names[k]), j;

        for (j = 0; j < kl && j < len && upper(l[s + j]) == mode_names[k][j]; j++)
            ;
        if (j == kl && kl == len)
            m = k;
    }
    if (m < 0)
        return -1;
    /* the rest is the name */
    while (i < n && is_space(l[i]))
        i++;
    {
        int k = 0;

        while (i < n && l[i] != '\r' && l[i] != '\n' && k < SAT_NAME - 1)
            name[k++] = l[i++];
        while (k > 0 && is_space(name[k - 1]))
            k--;
        name[k] = 0;
    }
    *catalog = cat;
    *down_hz = (uint32_t)hz;
    *mode = m;
    return 1;
}

/* the lines of a buffer, one at a time */
struct lines {
    const char *b;
    int n, at;
};

static int next_line(struct lines *ls, const char **l, int *len)
{
    int s = ls->at;

    if (ls->at >= ls->n)
        return 0;
    while (ls->at < ls->n && ls->b[ls->at] != '\n')
        ls->at++;
    *l = ls->b + s;
    *len = ls->at - s;
    if (*len && (*l)[*len - 1] == '\r')
        (*len)--;
    if (ls->at < ls->n)
        ls->at++;
    return 1;
}

static void copy_name(char *out, const char *l, int n)
{
    int s = 0, k = 0;

    while (s < n && is_space(l[s]))
        s++;
    if (n - s >= 2 && l[s] == '0' && l[s + 1] == ' ')      /* the "0 NAME" form */
        s += 2;
    while (s < n && k < SAT_NAME - 1)
        out[k++] = l[s++];
    while (k > 0 && is_space(out[k - 1]))
        k--;
    out[k] = 0;
}

int sat_list_build(struct sat_set *s, const char *tle, int tn, const char *sats, int sn)
{
    struct { uint32_t cat, hz; int mode; char name[SAT_NAME]; int found; } want[SAT_MAX];
    int nwant = 0;
    struct lines ls;
    const char *l, *prev = 0, *l1 = 0;
    int len, prev_len = 0, l1_len = 0;

    memset(s, 0, sizeof *s);
    if (sats) {
        ls = (struct lines){ sats, sn, 0 };
        while (next_line(&ls, &l, &len)) {
            uint32_t cat, hz;
            int mode, r;
            char name[SAT_NAME];

            r = sat_list_line(l, len, &cat, &hz, &mode, name);
            if (r < 0)
                s->sats_bad++;
            if (r <= 0)
                continue;
            s->sats_lines++;
            if (nwant == SAT_MAX) {
                s->more = 1;
                continue;
            }
            want[nwant].cat = cat;
            want[nwant].hz = hz;
            want[nwant].mode = mode;
            want[nwant].found = 0;
            memcpy(want[nwant].name, name, SAT_NAME);
            if (sat_list_up(l, len, mode, &s->e[nwant].up) < 0)     /* its slot, filled below */
                s->up_bad++;            /* listened to all the same */
            nwant++;
        }
    }
    /* the element sets: the slot of a wanted one is its SATS.TXT row; a
     * satellite listed twice (two downlinks) gets the set in both */
    ls = (struct lines){ tle, tn, 0 };
    while (next_line(&ls, &l, &len)) {
        if (len >= 69 && l[0] == '1' && l[1] == ' ') {
            l1 = l;
            l1_len = len;
            continue;
        }
        if (l1 && len >= 69 && l[0] == '2' && l[1] == ' ') {
            struct sat_tle t;
            char name[SAT_NAME] = "";

            if (prev && prev != l1)
                copy_name(name, prev, prev_len);
            if (sat_tle_parse(l1, l1_len, l, len, 1, &t)) {
                s->tle_bad++;
            } else {
                s->tle_sets++;
                if (sats) {
                    for (int k = 0; k < nwant; k++) {
                        if (want[k].cat == t.catalog && !want[k].found) {
                            struct sat_entry *e = &s->e[k];

                            want[k].found = 1;
                            e->tle = t;
                            memcpy(e->name, want[k].name[0] ? want[k].name : name, SAT_NAME);
                            e->down_hz = want[k].hz;
                            e->mode = (uint8_t)want[k].mode;
                        }
                    }
                } else if (s->n < SAT_MAX) {
                    struct sat_entry *e = &s->e[s->n++];

                    e->tle = t;
                    memcpy(e->name, name, SAT_NAME);
                } else {
                    s->more = 1;
                }
            }
            l1 = 0;
            prev = 0;
            continue;
        }
        l1 = 0;
        if (len) {
            prev = l;
            prev_len = len;
        }
    }
    if (sats) {
        /* the found ones, closed up in SATS.TXT's order */
        int n = 0;

        for (int k = 0; k < nwant; k++) {
            if (!want[k].found) {
                if (!s->missing++)
                    s->first_missing = want[k].cat;
                continue;
            }
            if (n != k)
                s->e[n] = s->e[k];
            n++;
        }
        s->n = n;
    }
    for (int k = 0; k < s->n; k++)      /* no name anywhere: the number */
        if (!s->e[k].name[0]) {
            uint32_t c = s->e[k].tle.catalog;
            char d[12];
            int j = 0;

            do
                d[j++] = (char)('0' + c % 10);
            while ((c /= 10) && j < 11);
            for (int q = 0; q < j; q++)
                s->e[k].name[q] = d[j - 1 - q];
            s->e[k].name[j] = 0;
        }
    return s->n;
}

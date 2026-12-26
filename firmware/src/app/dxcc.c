/* See dxcc.h. */
#include "dxcc.h"

#include <string.h>

#define CALL_MAX 15
#define PARTS    4
#define KEY      6              /* tools/mkdxcc.py's */
#define ARGENTINA 100
#define GREECE    236

static int digit(char c)  { return c >= '0' && c <= '9'; }
static int letter(char c) { return c >= 'A' && c <= 'Z'; }

/* how a station works, not where: "/P" and the like */
static int how(const char *s)
{
    static const char *const t[] = { "P", "M", "A", "B", "J", "R", "T", "QRP", "QRPP", "LH", "LGT", "MOB", "PM" };

    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++)
        if (!strcmp(s, t[i]))
            return 1;
    return 0;
}

/* the first @n characters of @s as the table's keys are */
static uint32_t pack(const char *s, int n)
{
    uint32_t v = 0;

    for (int i = 0; i < KEY; i++) {
        char c = i < n ? s[i] : 0;

        v = v * 37u + (digit(c) ? (uint32_t)(c - '0') + 1u : letter(c) ? (uint32_t)(c - 'A') + 11u : 0u);
    }
    return v;
}

/* the longest prefix in the table that @s starts with, or NULL */
static const struct dxcc_val *look(const char *s)
{
    int n = (int)strlen(s);

    for (n = n > KEY ? KEY : n; n > 0; n--) {
        uint32_t k = pack(s, n), lo = 0, hi = dxcc_n_keys;

        while (lo < hi) {
            uint32_t mid = (lo + hi) / 2;

            if (dxcc_keys[mid] < k)
                lo = mid + 1;
            else
                hi = mid;
        }
        if (lo < dxcc_n_keys && dxcc_keys[lo] == k)
            return &dxcc_vals[dxcc_key_val[lo]];
    }
    return 0;
}

static const char conts[7][3] = { "NA", "SA", "EU", "AF", "OC", "AS", "AN" };

static void put(struct dxcc_info *o, uint16_t dxcc, uint8_t cq, int cont, int sure)
{
    o->dxcc = dxcc;
    o->cq = cq;
    o->sure = (uint8_t)sure;
    memcpy(o->cont, conts[cont], sizeof o->cont);
}

/* an American call's grid square: the entity it lies in, 0 not one of these */
static int us_grid(const char *g, struct dxcc_info *o)
{
    static const struct { char sq[5]; uint16_t dxcc; uint8_t cq, cont; } isles[] = {
        { "FK58", 202, 8, 0 }, { "FK68", 202, 8, 0 },           /* Puerto Rico; FK78 is the Virgin Islands' too */
        { "FK77", 285, 8, 0 },                                  /* St. Croix */
        { "QK23", 103, 27, 4 },                                 /* Guam */
        { "QK24", 166, 27, 4 }, { "QK25", 166, 27, 4 },         /* Rota, Saipan */
        { "FK29", 105, 8, 0 },                                  /* Guantanamo Bay */
    };
    char s[5];
    int lon, lat;

    for (int i = 0; i < 4; i++) {
        s[i] = g[i] >= 'a' && g[i] <= 'z' ? (char)(g[i] - 'a' + 'A') : g[i];
        if (i < 2 ? s[i] < 'A' || s[i] > 'R' : !digit(s[i]))
            return 0;
    }
    s[4] = 0;
    lon = (s[0] - 'A') * 20 + (s[2] - '0') * 2 - 180;           /* its south-west corner */
    lat = (s[1] - 'A') * 10 + (s[3] - '0') - 90;
    if (lat >= 24 && lat < 50 && lon >= -126 && lon < -66) {
        put(o, DXCC_USA, 0, 0, 1);
    } else if (lat >= 51 && lat < 72 && lon < -130) {
        put(o, 6, 1, 0, 1);                                     /* Alaska */
    } else if (lat >= 18 && lat < 23 && lon >= -162 && lon < -154) {
        put(o, 110, 31, 4, 1);                                  /* Hawaii */
    } else {
        for (unsigned i = 0; i < sizeof isles / sizeof isles[0]; i++)
            if (!strcmp(isles[i].sq, s)) {
                put(o, isles[i].dxcc, isles[i].cq, isles[i].cont, 1);
                return 1;
            }
        return 0;
    }
    return 1;
}

int dxcc_of(const char *call, const char *grid, struct dxcc_info *out)
{
    char buf[CALL_MAX + 2], *part[PARTS];
    const struct dxcc_val *v, *home;
    int n = 0, parts = 1, base = 0, where = -1, area = 0, last, doubt = 0;

    memset(out, 0, sizeof *out);
    if (!call)
        return 0;
    part[0] = buf;
    for (; call[n]; n++) {
        char c = call[n];

        if (n >= CALL_MAX)
            return 0;
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        if (c == '/') {
            if (parts == PARTS)
                return 0;
            c = 0;
            part[parts++] = &buf[n + 1];
        } else if (!letter(c) && !digit(c)) {
            return 0;
        }
        buf[n] = c;
    }
    buf[n] = 0;
    for (int i = 1; i < parts; i++)
        if (strlen(part[i]) > strlen(part[base]))
            base = i;
    /* the home call: a letter and a digit in the first three, a letter last */
    last = (int)strlen(part[base]) - 1;
    {
        int l = 0, d = 0;

        for (int i = 0; i < last; i++) {
            l |= letter(part[base][i]);
            d |= digit(part[base][i]);
        }
        if (last < 2 || !l || !d || !letter(part[base][last]))
            return 0;
    }
    if (!(home = look(part[base])))
        return 0;
    for (int i = 0; i < parts; i++) {
        if (i == base)
            continue;
        if (!strcmp(part[i], "MM") || !strcmp(part[i], "AM"))
            return 0;                                   /* at sea, in the air: no entity */
        if (!part[i][0])
            return 0;
        if (i > base && home->dxcc == ARGENTINA && (!part[i][1] || (part[i][0] == 'X' && !part[i][2]))) {
            doubt |= part[i][0] == 'Z';                 /* its provinces; Z is its Antarctic too */
            continue;
        }
        if (i > base && how(part[i])) {                 /* ("M/W1ABC" is in England) */
            doubt |= home->dxcc == GREECE && part[i][0] == 'A';         /* SV2ABC/A: Mount Athos */
            continue;
        }
        if (!part[i][1] && digit(part[i][0]))
            area = part[i][0];
        else if (i > base && home->dxcc == DXCC_USA && digit(part[i][0]) && letter(part[i][1]) &&
                 letter(part[i][2]) && !part[i][3])
            area = part[i][0];                          /* W1ABC/4GA: the area and the state */
        else if (strlen(part[i]) <= 4 && where < 0)
            where = i;
        else
            return 0;
    }
    if (where >= 0) {                                   /* it says itself where it is */
        if (!(v = look(part[where])))
            return 0;
        put(out, v->dxcc, v->cq, v->bits & DXCC_V_CONT, !(v->bits & DXCC_V_LIKELY) && !area);
        return 1;
    }
    out->us = home->dxcc == DXCC_USA || home->bits & DXCC_V_US;
    if (!strncmp(part[base], "KG4", 3)) {               /* Guantanamo Bay has two letters after it */
        out->us = 1;
        if (last != 4) {
            put(out, DXCC_USA, 0, 0, 1);
            if (grid && strlen(grid) >= 4 && !us_grid(grid, out))
                out->sure = 0;
            return 1;
        }
        put(out, 105, 8, 0, 0);
        (void)(grid && strlen(grid) >= 4 && us_grid(grid, out));
        return 1;
    }
    v = home;
    if (area) {                                         /* "UA9ABC/3": the call as if of area 3 */
        for (int i = last; i > 0; i--)
            if (digit(part[base][i]) && letter(part[base][i + 1])) {
                part[base][i] = (char)area;
                break;
            }
        if (!(v = look(part[base])))
            return 0;
    }
    put(out, v->dxcc, v->cq, v->bits & DXCC_V_CONT,
        !doubt && !(v->bits & (DXCC_V_LIKELY | DXCC_V_US)) && (!area || (v->dxcc == home->dxcc && !(home->bits & DXCC_V_US))));
    if (out->us && grid && strlen(grid) >= 4 && !us_grid(grid, out))
        out->sure = 0;                                  /* an American abroad who does not say so */
    return 1;
}

void dxcc_about(uint16_t dxcc, char cont[3], uint8_t *cq)
{
    int c = -1, z = -1;

    for (int i = 0; i < dxcc_n_keys; i++) {
        const struct dxcc_val *v = &dxcc_vals[dxcc_key_val[i]];
        int vc = v->bits & DXCC_V_CONT;

        if (v->dxcc != dxcc)
            continue;
        c = c < 0 || c == vc ? vc : 9;
        z = z < 0 || z == v->cq ? v->cq : 0;
    }
    memcpy(cont, c < 0 || c > 6 ? "\0\0" : conts[c], 3);
    *cq = z < 0 ? 0 : (uint8_t)z;
}

#define Z(n) (1ull << (n))
uint64_t dxcc_zones(uint16_t dxcc, int *index)
{
    static const struct { uint16_t dxcc; uint64_t zones; } t[DXCC_MANY] = {
        { DXCC_USA, Z(3) | Z(4) | Z(5) },
        { 1, Z(1) | Z(2) | Z(3) | Z(4) | Z(5) },                        /* Canada */
        { 54, Z(16) | Z(17) },                                          /* European Russia */
        { 248, Z(15) | Z(33) },                                         /* Italy */
        { 15, Z(16) | Z(17) | Z(18) | Z(19) },                          /* Asiatic Russia */
        { 318, Z(23) | Z(24) },                                         /* China */
        { 150, Z(29) | Z(30) },                                         /* Australia */
        { 13, Z(12) | Z(13) | Z(29) | Z(30) | Z(32) | Z(38) | Z(39) },  /* Antarctica */
    };

    for (int i = 0; i < DXCC_MANY; i++)
        if (t[i].dxcc == dxcc) {
            *index = i;
            return t[i].zones;
        }
    return 0;
}

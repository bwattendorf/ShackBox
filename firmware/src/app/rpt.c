/* RPT.CSV's lines, and the distances to the repeaters: see rpt.h */
#include "dv_cs.h"
#include "radio.h"
#include "rpt.h"

#define FIELDS 10

static int upper(int c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

/* @len characters at @s the same as @word, case ignored */
static int is_word(const char *s, int len, const char *word)
{
    int i = 0;

    for (; i < len; i++)
        if (!word[i] || upper(s[i]) != upper(word[i]))
            return 0;
    return word[i] == 0;
}

/* @len characters of @s into @out (@room bytes): 0, or -1 if they do not fit */
static int copy(const char *s, int len, char *out, int room)
{
    if (len < 0 || len >= room)
        return -1;
    for (int i = 0; i < len; i++)
        out[i] = s[i];
    out[len] = 0;
    return 0;
}

/* a number with up to 6 decimals at @s (@len characters): x 10^6 into
 * @v, the sign into @neg (if @neg is 0, a sign is not taken); *@dot 1
 * if it had a '.'. 1, or 0 if it is not one. */
static int decimal(const char *s, int len, uint64_t *v, int *neg, int *dot)
{
    uint64_t whole = 0, part = 0;
    int i = 0, digits = 0, decimals = 0;

    *dot = 0;
    if (neg) {
        *neg = 0;
        if (i < len && (s[i] == '-' || s[i] == '+'))
            *neg = s[i++] == '-';
    }
    for (; i < len && s[i] >= '0' && s[i] <= '9'; i++) {
        if (++digits > 10)
            return 0;
        whole = whole * 10 + (uint64_t)(s[i] - '0');
    }
    if (i < len && s[i] == '.') {
        *dot = 1;
        for (i++; i < len && s[i] >= '0' && s[i] <= '9'; i++) {
            if (++decimals > 6)
                return 0;
            part = part * 10 + (uint64_t)(s[i] - '0');
        }
    }
    if (i != len || (!digits && !decimals))
        return 0;
    for (int d = decimals; d < 6; d++)
        part *= 10;
    *v = whole * 1000000u + part;
    return 1;
}

/* a frequency or offset: MHz with a '.', Hz without; 1, or 0 */
static int hz_of(const char *s, int len, uint32_t *hz)
{
    uint64_t v;
    int dot;

    if (!decimal(s, len, &v, 0, &dot))
        return 0;
    if (!dot) {
        if (v % 1000000u)
            return 0;
        v /= 1000000u;                  /* as written: Hz */
    }
    if (v > 0xFFFFFFFFu)
        return 0;
    *hz = (uint32_t)v;
    return 1;
}

int rpt_parse_deg(const char *s, int len, int limit, int32_t *e6)
{
    uint64_t v;
    int neg, dot;

    if (!decimal(s, len, &v, &neg, &dot) || v > (uint64_t)limit * 1000000u)
        return 0;
    *e6 = neg ? -(int32_t)v : (int32_t)v;
    return 1;
}

int rpt_line(const char *s, int len, struct rpt *r)
{
    const char *f[FIELDS];
    int fl[FIELDS], n = 0, start = 0;
    char t[12];

    while (len > 0 && (s[len - 1] == ' ' || s[len - 1] == '\t' || s[len - 1] == '\r'))
        len--;
    while (start < len && (s[start] == ' ' || s[start] == '\t'))
        start++;
    if (start == len || s[start] == '#')
        return 0;
    if (len - start > RPT_LINE_MAX)
        return -1;
    /* the fields, spaces around each dropped */
    for (int i = start; ; ) {
        int a = i, b;

        while (i < len && s[i] != ',') {
            if (s[i] == '"' || ((unsigned char)s[i] < 0x20 && s[i] != '\t'))
                return -1;              /* no quotes; no control characters */
            i++;
        }
        if (n == FIELDS)
            return -1;
        b = i;
        while (a < b && (s[a] == ' ' || s[a] == '\t'))
            a++;
        while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t'))
            b--;
        f[n] = s + a;
        fl[n++] = b - a;
        if (i == len)
            break;
        i++;                            /* past the comma */
    }
    if (is_word(f[0], fl[0], "NAME"))
        return 0;                       /* the header line */
    if (n != 8 && n != 10)
        return -1;
    for (unsigned i = 0; i < sizeof *r; i++)
        ((char *)r)[i] = 0;
    if (!fl[0] || copy(f[0], fl[0], r->name, sizeof r->name))
        return -1;
    if (is_word(f[6], fl[6], "DV"))
        r->mode = RADIO_DV;
    else if (is_word(f[6], fl[6], "FM"))
        r->mode = RADIO_FM;
    else
        return -1;
    /* R1, R2 */
    if (copy(f[1], fl[1], t, 10) || dv_cs_take(DV_CS_R1, t, r->call))
        return -1;
    if (r->mode == RADIO_DV && !r->call[0])
        return -1;                      /* DV: the repeater to set R1 to */
    if (copy(f[2], fl[2], t, 10) || dv_cs_take(DV_CS_R2, t, r->gw))
        return -1;
    if (!r->gw[0] && r->call[0] && dv_cs_gateway(r->call, r->gw))
        return -1;
    if (dv_cs_pair(r->call, r->gw))
        return -1;
    /* the frequencies */
    if (!hz_of(f[3], fl[3], &r->hz) || !r->hz)
        return -1;
    if (!fl[4] || is_word(f[4], fl[4], "OFF"))
        r->duplex = 0;
    else if (is_word(f[4], fl[4], "-") || is_word(f[4], fl[4], "DUP-"))
        r->duplex = -1;
    else if (is_word(f[4], fl[4], "+") || is_word(f[4], fl[4], "DUP+"))
        r->duplex = 1;
    else
        return -1;
    if (fl[5] && !hz_of(f[5], fl[5], &r->offset_hz))
        return -1;
    if (copy(f[7], fl[7], r->group, sizeof r->group))
        return -1;
    /* the position: both or neither */
    if (n == 10 && (fl[8] || fl[9])) {
        if (!rpt_parse_deg(f[8], fl[8], 90, &r->lat_e6) || !rpt_parse_deg(f[9], fl[9], 180, &r->lon_e6))
            return -1;
        r->has_pos = 1;
    }
    return 1;
}

int rpt_parse(const char *text, struct rpt *list, int max, struct rpt_count *c)
{
    int line = 0;
    static struct rpt one;              /* not on the stack */

    c->found = c->bad = c->first_bad = c->dropped = 0;
    if (!text)
        return RPT_NOFILE;
    if ((unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF)
        text += 3;                      /* a UTF-8 mark, as some editors write */
    while (*text) {
        const char *s = text;
        int len = 0, r;

        while (s[len] && s[len] != '\n')
            len++;
        text = s[len] ? s + len + 1 : s + len;
        line++;
        r = rpt_line(s, len, &one);
        if (r < 0) {
            c->bad++;
            if (!c->first_bad)
                c->first_bad = line;
        } else if (r > 0) {
            if (list && c->found < max)
                list[c->found++] = one;
            else
                c->dropped++;
        }
    }
    return c->found ? RPT_OK : RPT_EMPTY;
}

/* ------------------------------------------------------------ distances */

/* cos() x 10000, every 5 degrees from 0 to 90 */
static const uint16_t cos5[19] = {
    10000, 9962, 9848, 9659, 9397, 9063, 8660, 8192, 7660, 7071,
    6428, 5736, 5000, 4226, 3420, 2588, 1736, 872, 0,
};

static uint32_t cos_e4(int32_t lat_e6)
{
    uint32_t a = (uint32_t)(lat_e6 < 0 ? -(int64_t)lat_e6 : lat_e6), i, f;

    if (a >= 90000000u)
        return 0;
    i = a / 5000000u;
    f = a % 5000000u;
    return cos5[i] - (uint32_t)((uint64_t)(cos5[i] - cos5[i + 1]) * f / 5000000u);
}

static uint64_t isqrt(uint64_t v)
{
    uint64_t r = 0, bit = (uint64_t)1 << 62;

    while (bit > v)
        bit >>= 2;
    while (bit) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}

uint32_t rpt_km(int32_t lat1, int32_t lon1, int32_t lat2, int32_t lon2)
{
    int64_t dy = (int64_t)lat2 - lat1, dx = (int64_t)lon2 - lon1;
    uint64_t d;

    if (dx > 180000000)
        dx -= 360000000;
    if (dx < -180000000)
        dx += 360000000;
    dx = dx * (int64_t)cos_e4((int32_t)(((int64_t)lat1 + lat2) / 2)) / 10000;
    d = isqrt((uint64_t)(dx * dx) + (uint64_t)(dy * dy));     /* degrees x 10^6 */
    return (uint32_t)((d * 111195u + 500000000u) / 1000000000u);      /* 111.195 km a degree */
}

uint32_t rpt_metres(int32_t lat1, int32_t lon1, int32_t lat2, int32_t lon2, int *point)
{
    int64_t dy = (int64_t)lat2 - lat1, dx = (int64_t)lon2 - lon1, ax, ay;

    if (dx > 180000000)
        dx -= 360000000;
    if (dx < -180000000)
        dx += 360000000;
    dx = dx * (int64_t)cos_e4((int32_t)(((int64_t)lat1 + lat2) / 2)) / 10000;
    ax = dx < 0 ? -dx : dx;
    ay = dy < 0 ? -dy : dy;
    if (point) {                        /* 0 N, 1 NE .. 7 NW: 0.4142 is tan(22.5 degrees) */
        if (ax * 10000 <= ay * 4142)
            *point = dy < 0 ? 4 : 0;
        else if (ay * 10000 <= ax * 4142)
            *point = dx < 0 ? 6 : 2;
        else
            *point = dy >= 0 ? (dx >= 0 ? 1 : 7) : (dx >= 0 ? 3 : 5);
    }
    return (uint32_t)(isqrt((uint64_t)(dx * dx) + (uint64_t)(dy * dy)) * 111195u / 1000000u);
}

void rpt_near(const struct rpt *list, int n, int32_t lat, int32_t lon, uint8_t *order, uint32_t *km)
{
    uint32_t *d = km;

    if (n > RPT_N)
        n = RPT_N;
    for (int i = 0; i < n; i++)
        d[i] = list[i].has_pos ? rpt_km(lat, lon, list[i].lat_e6, list[i].lon_e6) : 0xFFFFFFFFu;
    /* insertion sort: the same distances keep the file's order */
    for (int i = 0; i < n; i++) {
        int j = i;

        while (j > 0 && d[order[j - 1]] > d[i])
            j--;
        for (int k = i; k > j; k--)
            order[k] = order[k - 1];
        order[j] = (uint8_t)i;
    }
}

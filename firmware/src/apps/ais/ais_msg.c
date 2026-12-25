/* AIS's pure parts: see ais_msg.h */
#include "lib.h"
#include "ais_msg.h"

#define MIN_E4_DEG  600000              /* 1/10000 minute a degree */
#define HALF_TURN   (180 * MIN_E4_DEG)
#define FAR_M       500000

void ais_table_clear(struct ais_table *t)
{
    memset(t, 0, sizeof *t);
}

/* the decoder's text (padded with spaces or '@') cut at its end */
static void put_text(char *out, int cap, const char *in, int in_cap)
{
    int n = 0;

    while (n < in_cap && n < cap - 1 && in[n] && in[n] != '@') {
        out[n] = (char)(in[n] >= ' ' && in[n] < 127 ? in[n] : '?');
        n++;
    }
    while (n > 0 && out[n - 1] == ' ')
        n--;
    out[n] = 0;
}

int ais_table_put(struct ais_table *t, const struct sbx_ais_msg *m, uint32_t now)
{
    struct ais_ship *s = 0;
    int k = -1;

    if (!m->mmsi || m->mmsi > 999999999u)
        return -1;
    for (int i = 0; i < AIS_SHIPS; i++)
        if (t->s[i].mmsi == m->mmsi) {
            k = i;
            break;
        }
    if (k < 0) {                        /* a free place, else the one heard longest ago */
        k = 0;
        for (int i = 0; i < AIS_SHIPS; i++) {
            if (!t->s[i].mmsi) {
                k = i;
                break;
            }
            if (now - t->s[i].heard > now - t->s[k].heard)
                k = i;
        }
        memset(&t->s[k], 0, sizeof t->s[k]);
        t->s[k].mmsi = m->mmsi;
        t->s[k].sog = AIS_NO_SOG;
        t->s[k].cog = AIS_NO_COG;
        t->s[k].heading = AIS_NO_HDG;
        t->s[k].status = 15;
        t->s[k].cls = '?';
    }
    s = &t->s[k];
    s->heard = now;
    s->msgs++;
    s->last_type = (uint8_t)m->type;
    if (m->type >= 1 && m->type <= 3)
        s->cls = 'A';
    else if (m->type == 18 || m->type == 19 || (m->type == 24 && s->cls == '?'))
        s->cls = 'B';
    else if (m->type == 5)
        s->cls = 'A';
    if (m->has_pos && m->lat >= -90 * MIN_E4_DEG && m->lat <= 90 * MIN_E4_DEG && m->lon >= -HALF_TURN &&
        m->lon <= HALF_TURN) {
        s->has_pos = 1;
        s->lat = m->lat;
        s->lon = m->lon;
    }
    if (m->type == 1 || m->type == 2 || m->type == 3 || m->type == 18 || m->type == 19) {
        s->sog = (uint16_t)(m->sog >= 0 && m->sog <= AIS_NO_SOG ? m->sog : AIS_NO_SOG);
        s->cog = (uint16_t)(m->cog >= 0 && m->cog <= AIS_NO_COG ? m->cog : AIS_NO_COG);
        s->heading = (uint16_t)(m->heading >= 0 && m->heading < 360 ? m->heading : AIS_NO_HDG);
        if (m->type != 18 && m->type != 19)
            s->status = (uint8_t)(m->status & 15);
    }
    if ((m->type == 5 || (m->type == 24 && m->part == 0) || m->type == 19) && m->name[0])
        put_text(s->name, sizeof s->name, m->name, sizeof m->name);
    if (m->type == 5 || (m->type == 24 && m->part == 1)) {
        if (m->callsign[0])
            put_text(s->call, sizeof s->call, m->callsign, sizeof m->callsign);
        if (m->ship_type > 0 && m->ship_type < 256)
            s->ship_type = (uint8_t)m->ship_type;
    }
    return k;
}

int ais_table_order(const struct ais_table *t, uint8_t order[AIS_SHIPS])
{
    int n = 0;

    for (int i = 0; i < AIS_SHIPS; i++) {
        int j;

        if (!t->s[i].mmsi)
            continue;
        /* newest first: by when heard, later first (the clock's wrap aside) */
        for (j = n; j > 0 && (int32_t)(t->s[i].heard - t->s[order[j - 1]].heard) > 0; j--)
            order[j] = order[j - 1];
        order[j] = (uint8_t)i;
        n++;
    }
    return n;
}

/* "DDD MM.mmm" and the hemisphere */
static int one_pos(char *out, int cap, int32_t v, int deg_digits, char pos, char neg)
{
    char h = v < 0 ? neg : pos;
    uint32_t a = (uint32_t)(v < 0 ? -v : v);
    uint32_t deg = a / MIN_E4_DEG, rest = a % MIN_E4_DEG;   /* 1/10000 minute */
    uint32_t thou = (rest + 5) / 10;                        /* 1/1000 minute, rounded */

    if (thou >= 60000) {
        thou -= 60000;
        deg++;
    }
    return format(out, cap, deg_digits == 3 ? "%03lu %02lu.%03lu%c" : "%02lu %02lu.%03lu%c", (unsigned long)deg,
                  (unsigned long)(thou / 1000), (unsigned long)(thou % 1000), h);
}

void ais_pos_text(char *out, int cap, int32_t lat, int32_t lon)
{
    int n;

    if (cap < 1)
        return;
    n = one_pos(out, cap, lat, 2, 'N', 'S');
    if (n < cap - 1) {
        out[n++] = ' ';
        out[n] = 0;
        one_pos(out + n, cap - n, lon, 3, 'E', 'W');
    }
}

void ais_age_text(char *out, int cap, uint32_t s)
{
    if (s < 60)
        format(out, cap, "%lus", (unsigned long)s);
    else if (s < 3600)
        format(out, cap, "%lum", (unsigned long)(s / 60));
    else if (s < 86400)
        format(out, cap, "%luh", (unsigned long)(s / 3600));
    else
        format(out, cap, "%lud", (unsigned long)(s / 86400));
}

void ais_cols(struct ais_cols *c, const struct ais_ship *s, uint32_t now)
{
    char cog[8], sog[8];

    format(c->mmsi, sizeof c->mmsi, "%09lu", (unsigned long)s->mmsi);
    format(c->name, sizeof c->name, "%s", s->name[0] ? s->name : s->call[0] ? s->call : "-");
    if (s->has_pos)
        ais_pos_text(c->pos, sizeof c->pos, s->lat, s->lon);
    else
        format(c->pos, sizeof c->pos, "%s", "---");
    if (s->cog < AIS_NO_COG)
        format(cog, sizeof cog, "%03u", (unsigned)(s->cog / 10));
    else
        format(cog, sizeof cog, "%s", "---");
    if (s->sog < AIS_NO_SOG)            /* 1022: 102.2 knots or more */
        format(sog, sizeof sog, "%u.%u", (unsigned)(s->sog / 10), (unsigned)(s->sog % 10));
    else
        format(sog, sizeof sog, "%s", "---");
    format(c->course, sizeof c->course, "%s %s", cog, sog);
    ais_age_text(c->age, sizeof c->age, now - s->heard);
}

/* cos(x) times 32768 for x in [0, pi/2], x in radians times 2^28, by its
 * series to x^10 (the next term under 3e-7 there) */
static int32_t cos_q15_rad(int64_t x)
{
    const int64_t one = (int64_t)1 << 28;
    int64_t x2 = x * x >> 28, term = one, sum = one;

    for (int k = 1; k <= 5; k++) {
        term = -term * x2 / one / ((2 * k - 1) * (2 * k));
        sum += term;
    }
    sum = (sum + (1 << 12)) >> 13;      /* 2^28 to 2^15 */
    return (int32_t)(sum < 0 ? 0 : sum);
}

int32_t ais_cos_q15(int32_t lat)
{
    int64_t a = lat < 0 ? -(int64_t)lat : lat;

    if (a >= 90 * MIN_E4_DEG)
        return 0;
    /* radians times 2^28: a / 600000 degrees * pi / 180; pi as 843314857 / 2^28 */
    return cos_q15_rad(a * 843314857 / (180LL * MIN_E4_DEG));
}

int ais_offset(int32_t own_lat_e6, int32_t own_lon_e6, int32_t lat, int32_t lon, int32_t *e, int32_t *n)
{
    int64_t olat = (int64_t)own_lat_e6 * 6 / 10, olon = (int64_t)own_lon_e6 * 6 / 10;    /* to 1/10000 minute */
    int64_t dlat = lat - olat, dlon = lon - olon, de, dn;

    if (dlon > HALF_TURN)               /* across the date line */
        dlon -= 2 * (int64_t)HALF_TURN;
    if (dlon < -HALF_TURN)
        dlon += 2 * (int64_t)HALF_TURN;
    /* a minute of latitude is 1852 m; of longitude, 1852 m times the cosine
     * at the middle latitude */
    dn = dlat * 1852 / 10000;
    de = dlon * 1852 / 10000 * ais_cos_q15((int32_t)((olat + lat) / 2)) / 32768;
    if (dn > FAR_M || dn < -FAR_M || de > FAR_M || de < -FAR_M)
        return -1;
    *e = (int32_t)de;
    *n = (int32_t)dn;
    return 0;
}

uint32_t ais_dist(int32_t e, int32_t n)
{
    uint64_t v = (uint64_t)((int64_t)e * e) + (uint64_t)((int64_t)n * n), r = 0, bit = (uint64_t)1 << 62;

    while (bit > v)
        bit >>= 2;
    while (bit) {                       /* the integer square root */
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return (uint32_t)r;
}

int ais_bearing(int32_t e, int32_t n)
{
    int64_t ax = e < 0 ? -(int64_t)e : e, ay = n < 0 ? -(int64_t)n : n, z, a;

    if (!ax && !ay)
        return 0;
    /* atan(z) for z in 0..1 as 45 z + 15.64 z (1 - z) degrees (within a
     * quarter of a degree), in tenths, z in 1/65536 */
    z = ax <= ay ? (ax << 16) / ay : (ay << 16) / ax;
    a = (z * (450 * 65536 + 156 * (65536 - z))) >> 32;
    if (ax > ay)
        a = 900 - a;                    /* from north: nearer east */
    if (e >= 0 && n < 0)
        a = 1800 - a;
    else if (e < 0 && n < 0)
        a = 1800 + a;
    else if (e < 0)
        a = 3600 - a;
    return (int)((a + 5) / 10 % 360);
}

int ais_rotate_due(uint32_t size, uint32_t add)
{
    return size > 0 && size + add > AIS_FILE_MAX;
}

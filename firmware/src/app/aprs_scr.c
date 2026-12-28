/* The full-screen APRS map's arithmetic: see aprs_scr.h */
#include "aprs_scr.h"
#include "maiden.h"

#define DEG       1000000
#define M_PER_DEG 111195                /* crates/aprs/src/map.rs */
#define FAR_M     500000                /* the flat map's distances up to here */
#define FINGER    18                    /* pixels: a finger on a symbol */
#define GAP       2                     /* pixels kept between two things */

static uint32_t cos_q15(int32_t lat_e6)
{
    int64_t s, c;

    maiden_sin_cos((int64_t)lat_e6 * 18740330 / 1000000, &s, &c);   /* 2^30 pi / 180 a degree */
    c = (c + (1 << 14)) >> 15;
    return c < 1 ? 1 : (uint32_t)c;     /* never 0: the pole can still be turned back into a place */
}

static int64_t wrap(int64_t dlon)
{
    return dlon > 180 * DEG ? dlon - 360 * DEG : dlon < -180 * DEG ? dlon + 360 * DEG : dlon;
}

int asv_set(struct asv *v, int32_t lat, int32_t lon, uint32_t mpp, int w, int h)
{
    if (lat > 90 * DEG || lat < -90 * DEG || lon > 180 * DEG || lon < -180 * DEG || !mpp || w <= 0 || h <= 0)
        return -1;
    v->lat = lat;
    v->lon = lon;
    v->mpp = mpp;
    v->w = (int16_t)w;
    v->h = (int16_t)h;
    v->cos = cos_q15(lat);
    return 0;
}

/* to the nearest pixel, halves away from the centre */
static int64_t pixels(int64_t m, int64_t mpp)
{
    return (2 * m + (m > 0 ? mpp : m < 0 ? -mpp : 0)) / (2 * mpp);
}

int asv_xy(const struct asv *v, int32_t lat, int32_t lon, int *x, int *y)
{
    int64_t east = wrap((int64_t)lon - v->lon) * M_PER_DEG * v->cos / ((int64_t)DEG << 15);
    int64_t north = ((int64_t)lat - v->lat) * M_PER_DEG / DEG;
    int64_t px = pixels(east, v->mpp), py = pixels(north, v->mpp);

    if (px > 30000 || px < -30000 || py > 30000 || py < -30000)
        return -1;
    *x = v->w / 2 + (int)px;
    *y = v->h / 2 - (int)py;
    return 0;
}

void asv_at(const struct asv *v, int x, int y, int32_t *lat, int32_t *lon)
{
    int64_t east = (int64_t)(x - v->w / 2) * v->mpp, north = (int64_t)(v->h / 2 - y) * v->mpp;
    int64_t la = v->lat + north * DEG / M_PER_DEG;
    int64_t dlon = east * ((int64_t)DEG << 15) / ((int64_t)M_PER_DEG * v->cos);

    if (dlon > 180 * DEG)               /* half the world at most */
        dlon = 180 * DEG;
    if (dlon < -180 * DEG)
        dlon = -180 * DEG;
    *lat = (int32_t)(la > 90 * DEG ? 90 * DEG : la < -90 * DEG ? -90 * DEG : la);
    *lon = (int32_t)wrap(v->lon + dlon);
}

void asv_drag(struct asv *v, int dx, int dy)
{
    int32_t lat, lon;

    asv_at(v, v->w / 2 - dx, v->h / 2 - dy, &lat, &lon);
    asv_set(v, lat, lon, v->mpp, v->w, v->h);
}

uint32_t asv_bar(uint32_t mpp, int max, int *px)
{
    static const uint8_t mant[3] = { 1, 2, 5 };
    uint64_t room = (uint64_t)mpp * (uint64_t)(max > 0 ? max : 0), best = 0;

    for (uint64_t d = 1; mpp && d <= room; d *= 10)
        for (int i = 0; i < 3; i++)
            if (d * mant[i] <= room && d * mant[i] <= 5000000)
                best = d * mant[i];
    *px = mpp ? (int)(best / mpp) : 0;
    return (uint32_t)best;
}

uint32_t asv_path(int32_t lat1, int32_t lon1, int32_t lat2, int32_t lon2, int *deg)
{
    int64_t cos = cos_q15((int32_t)(((int64_t)lat1 + lat2) / 2));
    int64_t e = wrap((int64_t)lon2 - lon1) * M_PER_DEG * cos / ((int64_t)DEG << 15);
    int64_t n = ((int64_t)lat2 - lat1) * M_PER_DEG / DEG, len, a;
    int64_t up = n < 0 ? -n : n;
    int d;

    if (!e && !n) {
        *deg = 0;
        return 0;
    }
    /* the angle from north (or south, turned round) towards east; 256ths of
     * a metre, for the CORDIC's sake */
    a = maiden_to_axis(up * 256, e * 256, &len);
    d = (int)((a * 180 + (a < 0 ? -1686629713LL : 1686629713LL)) / 3373259426LL);   /* Q30 to degrees */
    if (n < 0)
        d = 180 - d;
    *deg = (d + 360) % 360;
    len = (len + 128) / 256;
    return len <= FAR_M ? (uint32_t)len : maiden_geo_km(lat1, lon1, lat2, lon2) * 1000u;
}

/* --------------------------------------------- symbols, labels, no overlap */

static int clash(const struct asv_box *a, const struct asv_box *b, int gap)
{
    return a->x < b->x + b->w + gap && b->x < a->x + a->w + gap &&
           a->y < b->y + b->h + gap && b->y < a->y + a->h + gap;
}

static struct asv_box sym_box(const struct asv_mark *m)
{
    int r = m->look == ASV_FULL ? ASV_SYM / 2 + 1 : 3;

    return (struct asv_box){ (int16_t)(m->x - r), (int16_t)(m->y - r), (int16_t)(2 * r + 1), (int16_t)(2 * r + 1) };
}

static int on_keep(const struct asv_box *b, const struct asv_box *keep, int n_keep)
{
    for (int i = 0; i < n_keep; i++)
        if (clash(b, &keep[i], 0))
            return 1;
    return 0;
}

/* the label's box @b where nothing is: no symbol, no label given yet, no key */
static int room(const struct asv_mark *m, int n, int me, const struct asv_box *b, int w, int h,
                const struct asv_box *keep, int n_keep)
{
    if (b->x < 1 || b->y < 1 || b->x + b->w > w - 1 || b->y + b->h > h - 1 || on_keep(b, keep, n_keep))
        return 0;
    for (int i = 0; i < n; i++) {
        struct asv_box s;

        if (m[i].label && clash(b, &m[i].lab, GAP))
            return 0;
        if (i == me || m[i].look == ASV_HIDE || m[i].town)
            continue;
        s = sym_box(&m[i]);
        if (clash(b, &s, 0))
            return 0;
    }
    return 1;
}

void asv_place(struct asv_mark *m, int n, int w, int h, const struct asv_box *keep, int n_keep)
{
    for (int i = 0; i < n; i++) {
        m[i].label = 0;
        m[i].look = m[i].x < 0 || m[i].y < 0 || m[i].x >= w || m[i].y >= h ? ASV_HIDE : ASV_FULL;
    }
    for (int i = 0; i < n; i++) {
        struct asv_box a;

        if (m[i].town || m[i].look == ASV_HIDE)
            continue;
        a = sym_box(&m[i]);
        for (int j = 0; j < i; j++) {
            struct asv_box b = sym_box(&m[j]);

            if (!m[j].town && m[j].look == ASV_FULL && clash(&a, &b, 0)) {
                m[i].look = ASV_DOT;
                break;
            }
        }
    }
    for (int i = 0; i < n; i++) {
        int r = m[i].look == ASV_FULL ? ASV_SYM / 2 + 3 : 5, lw = m[i].lw;
        struct asv_box at[4] = {
            { (int16_t)(m[i].x + r), (int16_t)(m[i].y - ASV_LAB_H / 2), (int16_t)lw, ASV_LAB_H },          /* right */
            { (int16_t)(m[i].x - r - lw), (int16_t)(m[i].y - ASV_LAB_H / 2), (int16_t)lw, ASV_LAB_H },     /* left */
            { (int16_t)(m[i].x - lw / 2), (int16_t)(m[i].y - r - ASV_LAB_H), (int16_t)lw, ASV_LAB_H },     /* over */
            { (int16_t)(m[i].x - lw / 2), (int16_t)(m[i].y + r), (int16_t)lw, ASV_LAB_H },                 /* under */
        };
        int tries = 4;

        if (m[i].look == ASV_HIDE || (!lw && !m[i].town))
            continue;
        if (m[i].town) {
            at[0] = (struct asv_box){ (int16_t)(m[i].x - lw / 2), (int16_t)(m[i].y - ASV_LAB_H / 2), (int16_t)lw,
                                      ASV_LAB_H };
            tries = lw > 0;
        }
        for (int k = 0; k < tries && !m[i].label; k++)
            if (room(m, n, i, &at[k], w, h, keep, n_keep)) {
                m[i].lab = at[k];
                m[i].label = 1;
            }
        if (m[i].town && !m[i].label)
            m[i].look = ASV_HIDE;
    }
}

int asv_hit(const struct asv_mark *m, int n, int x, int y)
{
    int32_t best = FINGER * FINGER + 1;
    int at = -1;

    for (int i = 0; i < n; i++) {
        int32_t dx = x - m[i].x, dy = y - m[i].y, d;

        if (m[i].town || m[i].look == ASV_HIDE || dx > FINGER || dx < -FINGER || dy > FINGER || dy < -FINGER)
            continue;
        d = dx * dx + dy * dy;
        if (d < best) {
            best = d;
            at = i;
        }
    }
    for (int i = 0; i < n && best > (ASV_SYM / 2) * (ASV_SYM / 2); i++)     /* not on a symbol: a label under it */
        if (!m[i].town && m[i].label && x >= m[i].lab.x && x < m[i].lab.x + m[i].lab.w &&
            y >= m[i].lab.y && y < m[i].lab.y + m[i].lab.h)
            return i;
    return at;
}

/* ----------------------------------------------------------- the list's order */

/* @a goes before @b */
static int before(const struct asv_key *a, const struct asv_key *b, int how)
{
    if (how == ASV_CALL) {
        const char *p = a->call, *q = b->call;

        while (*p && *p == *q)
            p++, q++;
        return (uint8_t)*p < (uint8_t)*q;
    }
    if (how == ASV_NEAREST)
        return a->dist_m >= 0 && (b->dist_m < 0 || a->dist_m < b->dist_m);
    return 0;
}

void asv_order(const struct asv_key *k, int n, int how, uint8_t *out)
{
    for (int i = 0; i < n; i++) {
        int j = i;

        for (; j > 0 && before(&k[i], &k[out[j - 1]], how); j--)
            out[j] = out[j - 1];
        out[j] = (uint8_t)i;
    }
}

/* ------------------------------------------------------------- the symbols */

enum asv_icon asv_icon(char table, char code)
{
    int second = table != '/';          /* '\\' and the overlays: the other table */

    switch (code) {
    case '>': case 'j': case 'v': case 'P': case '!':       /* car, jeep, van, police */
        return code == '!' && second ? ASI_CROSS : code == 'P' && second ? ASI_DOT : ASI_CAR;
    case 'k': case 'u': case 'U': case 'R': case 'f': case 't':     /* trucks, bus, RV, fire engine */
        return code == 'U' && second ? ASI_WX : second && (code == 'R' || code == 'f' || code == 't') ? ASI_DOT
                                                                                                    : ASI_TRUCK;
    case 'b': case '<':
        return second ? ASI_DOT : ASI_BIKE;
    case '[':
        return second ? ASI_WX : ASI_PERSON;
    case 's': case 'Y': case 'C':                            /* ship, yacht, canoe */
        return second && code != 's' ? ASI_DOT : ASI_BOAT;
    case '^': case '\'': case 'X': case 'g':                 /* aircraft, glider */
        return second && code != '^' ? ASI_DOT : ASI_PLANE;
    case 'O':
        return ASI_BALLOON;
    case '-': case 'y':
        return second && code == 'y' ? ASI_DOT : ASI_HOUSE;
    case ';':
        return ASI_TENT;
    case 'l': case 'I': case 'L': case 'B': case 'M':        /* computers, networks, a BBS */
        return second ? ASI_DOT : ASI_PC;
    case '_': case 'W': case '@':
        return ASI_WX;
    case '#': case 'r': case 'n':                            /* a digipeater, a repeater, a node */
        return second && code == 'n' ? ASI_DOT : ASI_TOWER;
    case '&':
        return ASI_GATE;
    case 'a': case 'h': case '+': case 'o':                  /* ambulance, hospital, aid, an emergency centre */
        return second && code != 'h' ? ASI_DOT : ASI_CROSS;
    default:
        return ASI_DOT;
    }
}

int asv_icon_class(enum asv_icon i)
{
    switch (i) {
    case ASI_CAR: case ASI_TRUCK: case ASI_BIKE: case ASI_PERSON: case ASI_BOAT: case ASI_PLANE: case ASI_BALLOON:
        return ASV_C_MOVES;
    case ASI_HOUSE: case ASI_TENT: case ASI_PC:
        return ASV_C_FIXED;
    case ASI_WX:
        return ASV_C_WX;
    case ASI_TOWER: case ASI_GATE:
        return ASV_C_NET;
    case ASI_CROSS:
        return ASV_C_HELP;
    default:
        return ASV_C_OTHER;
    }
}

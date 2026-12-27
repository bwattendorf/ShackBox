/* "Who heard my call": the pure glue. See heard.h. No RTOS, no socket, no
 * library call, so the host test (tests/test_heard.c) runs it. */
#include "heard.h"
#include "world_map.h"                  /* wmap_xy: a place to a pixel */
#include "lib.h"                        /* memcpy, memcmp, crc32 */

int heard_on_of(int saved)
{
    return saved == HEARD_SAVED_ON;
}

int heard_active(int saved)
{
    return HEARD_FETCH_WIRED && heard_on_of(saved);
}

/* ------------------------------------------------- the fetch planner */

void heard_plan_init(struct heard_plan *p)
{
    if (!p)
        return;
    p->wspr_at = INT64_MIN;
    p->psk_at = INT64_MIN;
    p->turn = 0;
}

/* seconds since a source's last query were sent >= its interval (or none
 * was ever sent): due. INT64_MIN means never sent, so always due. */
static int src_due(int64_t last_at, int64_t now_utc, uint32_t min_s)
{
    if (last_at == INT64_MIN)
        return 1;
    /* now_utc is known and >= 0 here; last_at is a real time we recorded.
     * A query sent "in the future" (the clock stepped back) is not due. */
    if (now_utc < last_at)
        return 0;
    return now_utc - last_at >= (int64_t)min_s;
}

int heard_plan_step(const struct heard_plan *p, const struct heard_in *in)
{
    int wspr, psk;

    if (!p || !in || !in->on || !in->ready || in->now_utc <= 0)
        return HEARD_DO_NONE;
    wspr = src_due(p->wspr_at, in->now_utc, in->wspr_min_s);
    psk = src_due(p->psk_at, in->now_utc, in->psk_min_s);
    if (wspr && psk)
        return p->turn ? HEARD_DO_PSK : HEARD_DO_WSPR;      /* both: alternate */
    if (wspr)
        return HEARD_DO_WSPR;
    if (psk)
        return HEARD_DO_PSK;
    return HEARD_DO_NONE;
}

void heard_plan_sent(struct heard_plan *p, int which, int64_t now_utc)
{
    if (!p)
        return;
    if (which == HEARD_DO_WSPR) {
        p->wspr_at = now_utc;
        p->turn = 1;                    /* next prefer PSKReporter */
    } else if (which == HEARD_DO_PSK) {
        p->psk_at = now_utc;
        p->turn = 0;
    }
}

int32_t heard_plan_wait_s(const struct heard_plan *p, const struct heard_in *in)
{
    int64_t ww, wp, w;

    if (!p || !in || !in->on || !in->ready || in->now_utc <= 0)
        return -1;
    /* each source's wait: 0 if due, else the seconds left */
    ww = (p->wspr_at == INT64_MIN) ? 0 : (int64_t)in->wspr_min_s - (in->now_utc - p->wspr_at);
    wp = (p->psk_at == INT64_MIN) ? 0 : (int64_t)in->psk_min_s - (in->now_utc - p->psk_at);
    if (ww < 0)
        ww = 0;
    if (wp < 0)
        wp = 0;
    w = ww < wp ? ww : wp;              /* the sooner of the two */
    if (w < 0)
        w = 0;
    if (w > 0x7FFFFFFF)
        w = 0x7FFFFFFF;
    return (int32_t)w;
}

uint32_t heard_plan_interval(uint32_t min_s, int fails)
{
    uint32_t v = min_s;

    while (fails-- > 0 && v < HEARD_WAIT_MAX_S)
        v *= 2;
    return v > HEARD_WAIT_MAX_S && min_s < HEARD_WAIT_MAX_S ? HEARD_WAIT_MAX_S : v;
}

/* when a spot was heard, for the order: one without a time is the oldest */
static int64_t spot_time(const sbx_heard_spot *s)
{
    return s->has_time ? s->time_utc : INT64_MIN;
}

int heard_merge(sbx_heard_spot *s, int n, const sbx_heard_spot *in, int n_in, int src)
{
    int kept = 0;

    for (int i = 0; i < n; i++)
        if (s[i].source != src)
            s[kept++] = s[i];
    for (int i = 0; i < n_in; i++) {
        int at = kept;

        if (in[i].source != src)
            continue;
        while (at > 0 && spot_time(&s[at - 1]) < spot_time(&in[i]))
            at--;
        if (at >= HEARD_MAX)
            continue;                   /* older than all there is room for */
        if (kept < HEARD_MAX)
            kept++;
        for (int k = kept - 1; k > at; k--)
            s[k] = s[k - 1];
        s[at] = in[i];
    }
    return kept;
}

/* ------------------------------------------------- the card cache */

static void put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put_u32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void put_u64(uint8_t *p, uint64_t v)
{
    put_u32(p, (uint32_t)v);
    put_u32(p + 4, (uint32_t)(v >> 32));
}

static uint16_t get_u16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | (uint16_t)p[1] << 8);
}

static uint32_t get_u32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint64_t get_u64(const uint8_t *p)
{
    return (uint64_t)get_u32(p) | (uint64_t)get_u32(p + 4) << 32;
}


int heard_cache_bytes(int n)
{
    if (n < 0)
        n = 0;
    if (n > HEARD_MAX)
        n = HEARD_MAX;
    return HEARD_CACHE_HEAD + (int)sizeof(sbx_heard_spot) * n + HEARD_CACHE_CRC;
}

int heard_cache_write(uint8_t *out, int cap, const sbx_heard_spot *s, int n, int have_own, int32_t own_lat_e6,
                      int32_t own_lon_e6, int64_t as_of_utc)
{
    int len, body;
    uint32_t crc;

    if (!out || n < 0 || n > HEARD_MAX || (n > 0 && !s))
        return -1;
    len = heard_cache_bytes(n);
    if (cap < len)
        return -1;
    memcpy(out, HEARD_CACHE_MAGIC, 8);
    out[8] = HEARD_CACHE_VER;
    out[9] = (uint8_t)sizeof(sbx_heard_spot);
    out[10] = have_own ? 1 : 0;
    out[11] = 0;
    put_u16(out + 12, (uint16_t)n);
    put_u16(out + 14, 0);
    put_u32(out + 16, (uint32_t)own_lat_e6);
    put_u32(out + 20, (uint32_t)own_lon_e6);
    put_u64(out + 24, (uint64_t)as_of_utc);
    if (n > 0)
        memcpy(out + HEARD_CACHE_HEAD, s, (unsigned)(sizeof(sbx_heard_spot) * (unsigned)n));
    body = HEARD_CACHE_HEAD + (int)sizeof(sbx_heard_spot) * n;
    crc = crc32(out, (uint32_t)body);
    put_u32(out + body, crc);
    return len;
}

int heard_cache_read(const uint8_t *in, uint32_t n, sbx_heard_spot *s, int cap, int *have_own,
                     int32_t *own_lat_e6, int32_t *own_lon_e6, int64_t *as_of_utc)
{
    uint32_t count, body, want, stored;
    int keep;

    if (!in || n < (uint32_t)(HEARD_CACHE_HEAD + HEARD_CACHE_CRC))
        return -1;
    if (memcmp(in, HEARD_CACHE_MAGIC, 8) != 0)
        return -1;
    if (in[8] != HEARD_CACHE_VER || in[9] != (uint8_t)sizeof(sbx_heard_spot))
        return -1;
    count = get_u16(in + 12);
    if (count > HEARD_MAX)
        return -1;
    body = (uint32_t)HEARD_CACHE_HEAD + (uint32_t)sizeof(sbx_heard_spot) * count;
    want = body + HEARD_CACHE_CRC;
    if (n != want)                      /* exactly the bytes the count calls for */
        return -1;
    stored = get_u32(in + body);
    if (crc32(in, body) != stored)
        return -1;
    if (have_own)
        *have_own = in[10] ? 1 : 0;
    if (own_lat_e6)
        *own_lat_e6 = (int32_t)get_u32(in + 16);
    if (own_lon_e6)
        *own_lon_e6 = (int32_t)get_u32(in + 20);
    if (as_of_utc)
        *as_of_utc = (int64_t)get_u64(in + 24);
    keep = (int)count;
    if (cap < keep)
        keep = cap < 0 ? 0 : cap;
    if (s && keep > 0)
        memcpy(s, in + HEARD_CACHE_HEAD, (unsigned)(sizeof(sbx_heard_spot) * (unsigned)keep));
    return keep;
}

/* ------------------------------------------------- the drawing data */

int heard_fade(const sbx_heard_spot *s, int64_t now_utc, int64_t as_of_utc)
{
    int64_t eff, age;

    if (!s || !s->has_time)
        return 255;
    eff = now_utc > 0 ? now_utc : as_of_utc;
    age = eff - s->time_utc;
    if (age < 0)
        return 255;                     /* a spot "in the future": full */
    if (age > HEARD_AGE_S)
        return 0;
    if (age <= HEARD_FADE_S)
        return 255;
    return 255 - (int)((int64_t)(255 - HEARD_DIM) * (age - HEARD_FADE_S) / (HEARD_AGE_S - HEARD_FADE_S));
}

int heard_draw_prep(const sbx_heard_spot *s, int n, int have_own, int32_t own_lat_e6, int32_t own_lon_e6,
                    int64_t now_utc, int64_t as_of_utc, int w, int h, struct heard_mark *out, int cap)
{
    int i, ox = 0, oy = 0, got = 0;

    if (!s || !out || cap <= 0 || w <= 0 || h <= 0 || n <= 0)
        return 0;
    if (n > HEARD_MAX)
        n = HEARD_MAX;
    if (have_own)
        wmap_xy(own_lat_e6, own_lon_e6, w, h, &ox, &oy);
    for (i = 0; i < n && got < cap; i++) {
        int opa = heard_fade(&s[i], now_utc, as_of_utc);
        int x, y;

        if (opa <= 0)
            continue;
        wmap_xy(s[i].lat_e6, s[i].lon_e6, w, h, &x, &y);
        out[got].mx = (int16_t)x;
        out[got].my = (int16_t)y;
        out[got].ox = (int16_t)ox;
        out[got].oy = (int16_t)oy;
        out[got].opa = (uint8_t)opa;
        out[got].has_line = have_own ? 1 : 0;
        out[got].src = s[i].source;
        out[got]._pad = 0;
        got++;
    }
    return got;
}

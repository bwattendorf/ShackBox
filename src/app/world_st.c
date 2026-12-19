/* The world map's stations: see world_st.h */
#include "world_st.h"

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

/* @a (kept in capitals) is @b, any case */
static int same_call(const char *a, const char *b)
{
    int i = 0;

    for (; a[i] && b[i]; i++)
        if (a[i] != upper(b[i]))
            return 0;
    return a[i] == b[i];
}

void wst_clear(struct wst_list *l)
{
    l->n = 0;
    l->seq++;
}

const struct wst *wst_find(const struct wst_list *l, const char *call)
{
    for (int i = 0; i < l->n; i++)
        if (same_call(l->s[i].call, call))
            return &l->s[i];
    return 0;
}

static int age_ok(const struct wst *s, uint32_t now_s)
{
    return now_s - s->heard_s <= WST_AGE_S;
}

int wst_note(struct wst_list *l, const char *call, const char *note)
{
    struct wst *s = (struct wst *)wst_find(l, call);
    int i = 0;

    if (!s)
        return -1;
    for (; note && note[i] && i < WST_NOTE - 1; i++)
        s->note[i] = note[i];
    s->note[i] = 0;
    l->seq++;
    return 0;
}

int wst_put(struct wst_list *l, const char *call, int32_t lat_e6, int32_t lon_e6, int src, int approx,
            int dv_mode, uint32_t now_s)
{
    struct wst *s = (struct wst *)wst_find(l, call);
    int n = 0;

    while (call[n])
        if (++n >= WST_CALL)
            return -1;
    if (!n || lat_e6 < -90000000 || lat_e6 > 90000000 || lon_e6 < -180000000 || lon_e6 > 180000000 ||
        src < 0 || src >= WST_SRC_N)
        return -1;
    if (s && approx && !s->approx && age_ok(s, now_s)) {
        s->heard_s = now_s;             /* its real place stays */
        l->seq++;
        return 0;
    }
    if (!s) {
        if (l->n < WST_N) {
            s = &l->s[l->n++];
        } else {                        /* full: the one heard longest ago goes */
            s = &l->s[0];
            for (int i = 1; i < WST_N; i++)
                if (now_s - l->s[i].heard_s > now_s - s->heard_s)
                    s = &l->s[i];
        }
        for (int i = 0; i <= n; i++)
            s->call[i] = upper(call[i]);
        s->note[0] = 0;
    }
    s->lat_e6 = lat_e6;
    s->lon_e6 = lon_e6;
    s->heard_s = now_s;
    s->src = (uint8_t)src;
    s->approx = approx ? 1 : 0;
    s->dv_mode = (uint8_t)(src == WST_DV ? dv_mode : 0);
    l->seq++;
    return 0;
}

void wst_expire(struct wst_list *l, uint32_t now_s)
{
    int k = 0;

    for (int i = 0; i < l->n; i++)
        if (age_ok(&l->s[i], now_s))
            l->s[k++] = l->s[i];
    if (k != l->n) {
        l->n = k;
        l->seq++;
    }
}

int wst_fade(const struct wst *s, uint32_t now_s)
{
    uint32_t age = now_s - s->heard_s;

    if (age > WST_AGE_S)
        return 0;
    if (age <= WST_FADE_S)
        return 255;
    return 255 - (int)((255 - WST_DIM) * (age - WST_FADE_S) / (WST_AGE_S - WST_FADE_S));
}

void wst_counts(const struct wst_list *l, uint32_t now_s, int count[WST_SRC_N])
{
    for (int i = 0; i < WST_SRC_N; i++)
        count[i] = 0;
    for (int i = 0; i < l->n; i++)
        if (age_ok(&l->s[i], now_s))
            count[l->s[i].src]++;
}

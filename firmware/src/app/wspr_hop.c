/* WSPR band hopping: see wspr_hop.h */
#include <string.h>
#include "wspr_hop.h"

static const struct { uint32_t hz; const char *name; } band[WSPR_HOP_BANDS] = {
    { 474200, "630m" }, { 1836600, "160m" }, { 3568600, "80m" }, { 5287200, "60m" }, { 7038600, "40m" },
    { 10138700, "30m" }, { 14095600, "20m" }, { 18104600, "17m" }, { 21094600, "15m" }, { 24924600, "12m" },
    { 28124600, "10m" }, { 50293000, "6m" }, { 144489000, "2m" },
};

uint32_t wspr_hop_hz(int i)
{
    return i >= 0 && i < WSPR_HOP_BANDS ? band[i].hz : 0;
}

const char *wspr_hop_name(int i)
{
    return i >= 0 && i < WSPR_HOP_BANDS ? band[i].name : "";
}

int wspr_hop_band_of(uint32_t dial_hz)
{
    for (int i = 0; i < WSPR_HOP_BANDS; i++)
        if (band[i].hz == dial_hz)
            return i;
    return dial_hz == WSPR_60M_HZ ? wspr_hop_band_of(5287200) : -1;
}

uint16_t wspr_hop_from_saved(uint16_t saved)
{
    uint16_t t = (uint16_t)((saved ^ WSPR_HOP_DEF) & WSPR_HOP_ALL);

    return saved > WSPR_HOP_ALL || !t ? WSPR_HOP_DEF : t;
}

uint16_t wspr_hop_to_saved(uint16_t ticked)
{
    return (uint16_t)((ticked & WSPR_HOP_ALL) ^ WSPR_HOP_DEF);
}

int wspr_hop_tick(struct wspr_hop *h, int i)
{
    uint16_t t;

    if (i < 0 || i >= WSPR_HOP_BANDS)
        return -1;
    t = (uint16_t)(h->ticked ^ (1u << i));
    if (!t)
        return -1;
    h->ticked = t;
    return 0;
}

void wspr_hop_start(struct wspr_hop *h)
{
    memset(h->b, 0, sizeof h->b);
    h->on = 1;
    h->band = -1;
    h->slot = -1;
    h->want_hz = 0;
    h->saved_hz = 0;
}

int wspr_hop_pick(const struct wspr_hop *h, int slot)
{
    int n = 0, k;

    for (int i = 0; i < WSPR_HOP_BANDS; i++)
        n += h->ticked >> i & 1;
    if (!n || slot < 0)
        return -1;
    k = slot % n;
    for (int i = 0; i < WSPR_HOP_BANDS; i++)
        if ((h->ticked >> i & 1) && !k--)
            return i;
    return -1;
}

static int next_slot(int32_t utc_ms)
{
    return (int)((utc_ms / WSPR_SLOT_MS + 1) % WSPR_DAY_SLOTS);
}

int wspr_hop_next(const struct wspr_hop *h, int32_t utc_ms, int *secs)
{
    if (!h->on || utc_ms < 0)
        return -1;
    *secs = wspr_slot_wait_s(utc_ms);
    return wspr_hop_pick(h, next_slot(utc_ms));
}

int wspr_hop_poll(struct wspr_hop *h, int32_t utc_ms, uint32_t now_ms, int hold, uint32_t hz_now, int mode_now,
                  uint32_t *hz)
{
    int slot, i;

    if (!h->on || hold || utc_ms < 0 || utc_ms % WSPR_SLOT_MS < WSPR_HOP_MS)
        return 0;
    slot = next_slot(utc_ms);
    if (slot == h->slot)
        return 0;
    h->slot = (int16_t)slot;
    i = wspr_hop_pick(h, slot);
    if (i < 0)
        return 0;
    if (!h->want_hz) {
        h->saved_hz = hz_now;
        h->saved_mode = mode_now;
    }
    h->band = (int8_t)i;
    if (h->want_hz == band[i].hz)       /* one band ticked: there already */
        return 0;
    *hz = h->want_hz = band[i].hz;
    h->tuned_ms = now_ms;
    return 1;
}

int wspr_hop_moved(const struct wspr_hop *h, uint32_t hz_now, int usb, uint32_t now_ms)
{
    return h->on && h->want_hz && now_ms - h->tuned_ms >= WSPR_HOP_MOVED_MS && (hz_now != h->want_hz || !usb);
}

int wspr_hop_stop(struct wspr_hop *h, int tuned_away, uint32_t *hz, int *mode)
{
    int back = h->on && h->want_hz && !tuned_away && h->saved_hz;

    h->on = 0;
    h->band = -1;
    if (back) {
        *hz = h->saved_hz;
        *mode = h->saved_mode;
    }
    return back;
}

void wspr_hop_heard(struct wspr_hop *h, const struct wspr_spot *x)
{
    int i = wspr_hop_band_of(x->dial_hz);

    if (!h->on || i < 0)
        return;
    if (h->b[i].spots < 0xFFFF)
        h->b[i].spots++;
    if (x->km > h->b[i].far_km)
        h->b[i].far_km = x->km;
}

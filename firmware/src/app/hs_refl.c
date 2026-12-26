/* A P25 or NXDN reflector's call: see hs_refl.h */
#include "lib.h"
#include "imbe.h"
#include "hs_refl.h"

/* silence, as the TAPR DCC 2016 talk on P25 linking prints it
 * (docs/PROVENANCE.md); our own decoder gives silence from it */
static const uint8_t imbe_quiet[HS_IMBE_BITS] = {
    0x04, 0x0C, 0xFD, 0x7B, 0xFB, 0x7D, 0xF2, 0x7B, 0x3D, 0x9E, 0x44
};

void hs_imbe_unpack(const uint8_t in[HS_IMBE_BITS], uint8_t out[HS_IMBE_AIR])
{
    uint8_t u[88];

    for (int i = 0; i < 88; i++)
        u[i] = in[i / 8] >> (7 - i % 8) & 1;
    imbe_encode_frame(u, out);
}

int hs_imbe_pack(const uint8_t in[HS_IMBE_AIR], uint8_t out[HS_IMBE_BITS])
{
    uint8_t u[88];
    imbe_errors e;

    imbe_decode_frame(in, u, &e);
    if (e.bad || e.etotal > 5) {     /* (more than 5: our decoder does not trust it either) */
        memcpy(out, imbe_quiet, sizeof imbe_quiet);
        return -1;
    }
    memset(out, 0, HS_IMBE_BITS);
    for (int i = 0; i < 88; i++)
        out[i / 8] |= (uint8_t)(u[i] << (7 - i % 8));
    return 0;
}

void hs_rg_reset(struct hs_rgate *g)
{
    uint32_t d = g->dropped;

    memset(g, 0, sizeof *g);
    g->dropped = d;
    g->crypt = -1;
    g->next = -1;
}

/* the stream may be another talker's now: "clear" has to be said again, and
 * what was held for it is not played */
static void doubt(struct hs_rgate *g)
{
    if (g->crypt == 0)
        g->crypt = -1;
    if (g->crypt < 0)
        g->n = 0;
    g->run = 0;
}

int hs_rg_voice(struct hs_rgate *g, const struct sbx_hsn_event *ev)
{
    int n = ev->voice_n > 0 && ev->voice_n <= SBX_HSN_VOICE_N ? ev->voice_n : 0, ours = 1;

    if (ev->source)
        g->src = ev->source;
    if (ev->dest)
        g->dst = ev->dest;
    if (ev->group)
        g->group = 1;
    if (n && ev->slot >= 0 && ev->slot < 18) {
        int jump = g->next >= 0 ? (ev->slot - g->next + 18) % 18 : 0;

        /* a place 1 to 3 back is one already played (a doubled or overtaken
           datagram); more than 3 of them in a row: the stream moved, follow */
        if (jump >= 15 && g->late < 3) {
            g->late++;
            g->dropped++;
            n = 0;
            ours = g->run >= 18 - jump;         /* overtaken, but of this same stream */
        } else {
            g->next = (int8_t)((ev->slot + 1) % 18);
            if (jump >= 3)
                doubt(g);
            if (g->run < 255)
                g->run++;
        }
    }
    /* encrypted: at once and to the call's end, whoever says it; clear only
       from a datagram that is surely this stream's */
    if (ev->crypt > 0)
        g->crypt = 1;
    else if (ev->crypt == 0 && g->crypt < 0 && ours)
        g->crypt = 0;
    if (n)
        g->late = 0;
    return n;
}

void hs_rg_gap(struct hs_rgate *g, const struct sbx_hsn_event *ev, uint32_t gap_ms)
{
    /* the place expected next proves nothing: a call that ended with its
     * superframe leaves 0 there, where the next talker's begins. A start
     * record is a new call, whenever it comes */
    if (ev->end || (ev->slot >= 0 && gap_ms < HS_RG_GAP_MS))
        return;
    doubt(g);
    g->run = 0;
    g->next = -1;                       /* its places begin anew */
    g->late = 0;
}

void hs_rg_keep(struct hs_rgate *g, const struct sbx_hsn_event *ev, int n)
{
    for (int i = 0; i < n; i++) {
        if (g->n >= HS_RG_HOLD) {       /* full: the oldest goes */
            memmove(g->f[0], g->f[1], sizeof g->f[0] * (HS_RG_HOLD - 1));
            g->n = HS_RG_HOLD - 1;
        }
        g->bits = ev->voice_bits;
        memcpy(g->f[g->n++], ev->voice[i], SBX_HSN_VOICE_BYTES);
    }
}

enum hs_rg_do hs_rg_hold(struct hs_rgate *g, const struct sbx_hsn_event *ev, uint32_t now)
{
    int n;

    if (!g->seen)
        g->first_ms = now;
    if (g->seen < 255)
        g->seen++;
    n = hs_rg_voice(g, ev);
    hs_rg_keep(g, ev, n);
    /* P25's voice (88 bits): not before it is said whether it is encrypted,
     * which every superframe does. Not said at the end, or after a whole
     * superframe: the call begins as one nobody knows that of (.crypt -1):
     * who is talking, no sound */
    if ((g->src && !(g->bits == 88 && g->crypt < 0)) || g->n >= HS_RG_HOLD || (ev->end && g->n))
        return HSRG_BEGIN;
    if (ev->end) {
        hs_rg_reset(g);
        return HSRG_NONE;
    }
    return HSRG_WAIT;
}

int hs_rg_due(const struct hs_rgate *g, uint32_t now)
{
    return (g->n || g->seen >= 3) && now - g->first_ms >= HS_RG_HOLD_MS;
}

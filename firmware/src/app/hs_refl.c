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

int hs_rg_voice(struct hs_rgate *g, const struct sbx_hsn_event *ev)
{
    if (ev->source)
        g->src = ev->source;
    if (ev->dest)
        g->dst = ev->dest;
    if (ev->group)
        g->group = 1;
    if (ev->crypt >= 0)
        g->crypt = (int8_t)(ev->crypt != 0);
    if (!ev->voice_n || ev->voice_n > SBX_HSN_VOICE_N)
        return 0;
    if (ev->slot >= 0 && ev->slot < 18) {
        /* a place 1 to 3 back is one already played (a doubled or overtaken
           datagram); more than 3 of them in a row: the stream moved, follow */
        if (g->next >= 0 && (ev->slot - g->next + 18) % 18 >= 15 && g->late < 3) {
            g->late++;
            g->dropped++;
            return 0;
        }
        g->next = (int8_t)((ev->slot + 1) % 18);
    }
    g->late = 0;
    return ev->voice_n;
}

enum hs_rg_do hs_rg_hold(struct hs_rgate *g, const struct sbx_hsn_event *ev, uint32_t now)
{
    int n;

    if (!g->seen)
        g->first_ms = now;
    if (g->seen < 255)
        g->seen++;
    n = hs_rg_voice(g, ev);
    for (int i = 0; i < n && g->n < HS_RG_HOLD; i++) {
        g->bits = ev->voice_bits;
        memcpy(g->f[g->n++], ev->voice[i], SBX_HSN_VOICE_BYTES);
    }
    /* P25's voice (88 bits): not before it is said whether it is encrypted,
     * which every superframe does. A call from its start says it before the
     * name; one joined in its middle waits a superframe at most */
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

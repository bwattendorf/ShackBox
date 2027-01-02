/* The data-mode pages' settings in the settings file: see dig_cfg.h */
#include <stddef.h>
#include "acars_msg.h"
#include "lib.h"
#include "dig_cfg.h"
#include "dig_tune.h"
#include "hell_rx.h"
#include "hell_strip.h"
#include "navtex_msg.h"
#include "pocsag_msg.h"
#include "pota.h"

#define NAVTEX_SCAN_BIT 26              /* navtex_st_off: above the 26 stations, the channels not scanned */

_Static_assert(offsetof(struct settings, rtty_mark) == DIG_CFG_FIRST, "dig_cfg's first byte");
_Static_assert(offsetof(struct settings, pad727) + 1 == DIG_CFG_END, "dig_cfg's bytes end at DIG_CFG_END");
_Static_assert(offsetof(struct settings, startup_cw) == DIG_CFG_END, "only SET > Display > Start-up Morse's bytes after them");

/* a tri-state byte: 0 @def, 1 OFF, 2 ON; anything else @def */
static int tri_get(uint8_t v, int def)
{
    return v == 1 ? 0 : v == 2 ? 1 : def;
}

/* -1 (the default) 0, OFF 1, ON 2 */
static uint8_t tri_put(int on)
{
    return on < 0 ? 0 : on ? 2 : 1;
}

/* an index + 1 byte: 0..@n - 1, or @def */
static int idx_get(uint8_t v, int n, int def)
{
    return v >= 1 && v <= n ? v - 1 : def;
}

static uint8_t idx_put(int i, int n)
{
    return i >= 0 && i < n ? (uint8_t)(i + 1) : 0;
}

/* a frequency: @lo..@hi, else @def */
static int hz_get(uint16_t v, int lo, int hi, int def)
{
    return v >= lo && v <= hi ? v : def;
}

static uint16_t hz_put(int hz, int lo, int hi)
{
    return hz >= lo && hz <= hi ? (uint16_t)hz : 0;
}

_Static_assert(sizeof(((struct settings *)0)->pota_park) == POTA_REF_MAX + 1, "a park fits");
_Static_assert(sizeof(((struct settings *)0)->pota_summit) == POTA_REF_MAX + 1, "a summit fits");

/* a saved reference: kept only if NUL-ended and of @prog's form (pota.c),
 * else "" (none typed) */
static void ref_get(const char *saved, int prog, char *out)
{
    char t[POTA_REF_MAX + 1];
    int n = 0;

    memset(out, 0, POTA_REF_MAX + 1);   /* every byte after the text 0 too */
    while (n <= POTA_REF_MAX && saved[n])
        n++;
    if (n > POTA_REF_MAX || !pota_ref_valid(prog, saved, t))
        return;                         /* no NUL (a damaged byte), or not of the form */
    for (n = 0; n < POTA_REF_MAX && t[n]; n++)
        out[n] = t[n];
}

static void ref_put(char *saved, const char *ref, int prog)
{
    memset(saved, 0, POTA_REF_MAX + 1);
    ref_get(ref, prog, saved);          /* only a valid one, NUL-ended */
}

#define HELL_TONE_TOP (HELL_TONE_MAX + HELL_FSK_SHIFT)   /* FSK-R's ink, a shift above */

int dig_cfg_rtty_shift_hz(const struct settings *s)
{
    return dig_shift_hz[idx_get(s->rtty_shift, DIG_SHIFTS, 0)];
}

void dig_cfg_read(const struct settings *s, struct dig_cfg *c)
{
    int set_pitch = s->cw_pitch >= DIG_CW_MIN && s->cw_pitch <= DIG_CW_MAX ? s->cw_pitch : DIG_CFG_CW_PITCH;

    c->rtty.mark = hz_get(s->rtty_mark, DIG_RTTY_LO, DIG_RTTY_HI, DIG_CFG_RTTY_MARK);
    c->rtty.shift_i = idx_get(s->rtty_shift, DIG_SHIFTS, 0);
    c->rtty.baud_i = idx_get(s->rtty_baud, DIG_BAUDS, 0);
    c->rtty.rev = tri_get(s->rtty_rev, 0);
    c->rtty.usos = tri_get(s->rtty_usos, 1);

    /* the decoder starts on the radio's own CW pitch (SET, MULTI's CW
     * PITCH) until a pitch of its own is saved: the tone a CW signal is
     * heard at */
    c->cw.pitch = hz_get(s->cwd_pitch, DIG_CW_MIN, DIG_CW_MAX, set_pitch);
    c->cw.autop = tri_get(s->cwd_auto, 1);

    c->psk.mode = s->psk_mode == 2 ? 1 : 0;
    c->psk.hz = hz_get(s->psk_hz, DIG_CFG_PSK_LO, DIG_CFG_PSK_HI, DIG_CFG_PSK_HZ);
    c->psk.afc = tri_get(s->psk_afc, 1);
    c->psk.sql_i = idx_get(s->psk_sql, DIG_CFG_PSK_SQLS, DIG_CFG_PSK_SQL);

    c->hell.tone = hz_get(s->hell_tone, HELL_TONE_MIN, HELL_TONE_TOP, DIG_CFG_HELL_TONE);
    c->hell.mode = s->hell_mode >= HELL_FELD && s->hell_mode <= HELL_FSKR ? s->hell_mode : HELL_FELD;
    c->hell.contrast = idx_get(s->hell_contrast, HELL_CONTRASTS, 1);
    c->hell.autos = tri_get(s->hell_auto, 1);

    c->navtex.stations = NAVTEX_ALL & ~s->navtex_st_off;
    c->navtex.subjects = NAVTEX_ALL & ~s->navtex_su_off;
    c->navtex.scan_off = s->navtex_st_off >> NAVTEX_SCAN_BIT & 7;
    if (c->navtex.scan_off == 7)
        c->navtex.scan_off = 0;         /* none left is no scan: all */
    c->navtex.autosave = tri_get(s->navtex_auto, -1);

    c->sstv.autosave = tri_get(s->sstv_auto, -1);

    c->acars.chan = idx_get(s->acars_chan, ACARS_CHANS, 0);
    c->acars.save = tri_get(s->acars_save, -1);

    c->ais.chan_b = s->ais_chan == 2;
    c->ais.save = tri_get(s->ais_save, -1);

    c->pocsag.baud_i = idx_get(s->pocsag_baud, POCSAG_BAUDS, 0);
    c->pocsag.save = tri_get(s->pocsag_save, -1);
    c->pocsag.ric = s->pocsag_ric <= POCSAG_RIC_MAX ? s->pocsag_ric : 0;

    c->pota.prog = s->pota_prog == 2 ? POTA_PROG_SOTA : s->pota_prog == 3 ? POTA_PROG_WWFF : POTA_PROG_POTA;
    c->pota.hunter = s->pota_side == 2;
    ref_get(s->pota_park, POTA_PROG_POTA, c->pota.ref[0]);
    ref_get(s->pota_summit, POTA_PROG_SOTA, c->pota.ref[1]);
    memset(c->pota.ref[2], 0, sizeof c->pota.ref[2]);
    pota_wwff_unpack(s->wwff_ref, c->pota.ref[2]);

    c->rptdir.range_i = idx_get(s->rptdir_range, DIG_CFG_RPT_RANGES, DIG_CFG_RPT_RANGE);
    c->rptdir.band_i = idx_get(s->rptdir_band, DIG_CFG_RPT_BANDS, 0);
    c->rptdir.ahead = tri_get(s->rptdir_ahead, 0);

    c->scout.slots = s->scout_slots >= 1 && s->scout_slots <= DIG_CFG_SCOUT_SLOTS ? s->scout_slots : 0;
    c->scout.off = s->scout_off;        /* bits past the bands, or all off: the page refuses those */

    c->kmem.cut = idx_get(s->kmem_cut, DIG_CFG_KMEM_CUTS, 0);
}

void dig_cfg_write(struct settings *s, const struct dig_cfg *c)
{
    s->rtty_mark = hz_put(c->rtty.mark, DIG_RTTY_LO, DIG_RTTY_HI);
    s->rtty_shift = idx_put(c->rtty.shift_i, DIG_SHIFTS);
    s->rtty_baud = idx_put(c->rtty.baud_i, DIG_BAUDS);
    s->rtty_rev = tri_put(c->rtty.rev);
    s->rtty_usos = tri_put(c->rtty.usos);

    s->cwd_pitch = hz_put(c->cw.pitch, DIG_CW_MIN, DIG_CW_MAX);
    s->cwd_auto = tri_put(c->cw.autop);

    s->psk_mode = c->psk.mode == 1 ? 2 : c->psk.mode == 0 ? 1 : 0;
    s->psk_hz = hz_put(c->psk.hz, DIG_CFG_PSK_LO, DIG_CFG_PSK_HI);
    s->psk_afc = tri_put(c->psk.afc);
    s->psk_sql = idx_put(c->psk.sql_i, DIG_CFG_PSK_SQLS);

    s->hell_tone = hz_put(c->hell.tone, HELL_TONE_MIN, HELL_TONE_TOP);
    s->hell_mode = c->hell.mode >= HELL_FELD && c->hell.mode <= HELL_FSKR ? (uint8_t)c->hell.mode : 0;
    s->hell_contrast = idx_put(c->hell.contrast, HELL_CONTRASTS);
    s->hell_auto = tri_put(c->hell.autos);

    s->navtex_st_off = (NAVTEX_ALL & ~c->navtex.stations) |
                       (c->navtex.scan_off < 7 ? (uint32_t)c->navtex.scan_off << NAVTEX_SCAN_BIT : 0);
    s->navtex_su_off = NAVTEX_ALL & ~c->navtex.subjects;
    s->navtex_auto = tri_put(c->navtex.autosave);

    s->sstv_auto = tri_put(c->sstv.autosave);

    s->acars_chan = idx_put(c->acars.chan, ACARS_CHANS);
    s->acars_save = tri_put(c->acars.save);

    s->ais_chan = c->ais.chan_b ? 2 : 1;
    s->ais_save = tri_put(c->ais.save);

    s->pocsag_baud = idx_put(c->pocsag.baud_i, POCSAG_BAUDS);
    s->pocsag_save = tri_put(c->pocsag.save);
    s->pad675 = 0;
    s->pocsag_ric = c->pocsag.ric <= POCSAG_RIC_MAX ? c->pocsag.ric : 0;

    s->pota_prog = c->pota.prog == POTA_PROG_SOTA ? 2 : c->pota.prog == POTA_PROG_WWFF ? 3 : 1;
    s->pota_side = c->pota.hunter ? 2 : 1;
    ref_put(s->pota_park, c->pota.ref[0], POTA_PROG_POTA);
    ref_put(s->pota_summit, c->pota.ref[1], POTA_PROG_SOTA);
    pota_wwff_pack(c->pota.ref[2], s->wwff_ref);
    memset(s->pad716, 0, sizeof s->pad716);

    s->rptdir_range = idx_put(c->rptdir.range_i, DIG_CFG_RPT_RANGES);
    s->rptdir_band = idx_put(c->rptdir.band_i, DIG_CFG_RPT_BANDS);
    s->rptdir_ahead = tri_put(c->rptdir.ahead);

    s->scout_slots = c->scout.slots >= 1 && c->scout.slots <= DIG_CFG_SCOUT_SLOTS ? (uint8_t)c->scout.slots : 0;
    s->scout_off = (uint16_t)c->scout.off;

    s->kmem_cut = idx_put(c->kmem.cut, DIG_CFG_KMEM_CUTS);
    s->pad727 = 0;
}

void dig_cfg_load(struct dig_cfg *c)
{
    struct settings s;

    settings_get(&s);
    dig_cfg_read(&s, c);
}

void dig_cfg_store(const struct dig_cfg *c)
{
    struct settings s;

    settings_get(&s);
    dig_cfg_write(&s, c);
    settings_set(&s);                   /* not changed: nothing to save */
}

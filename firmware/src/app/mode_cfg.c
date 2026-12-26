/* Job 02's mode settings: see mode_cfg.h */
#include <stddef.h>
#include "mode_cfg.h"

_Static_assert(offsetof(struct settings, ft8_slot) == 976, "mode_cfg's first byte");
_Static_assert(offsetof(struct settings, ft8_cq_tries) == 977, "ft8_cq_tries byte");
_Static_assert(offsetof(struct settings, wspr_off) == 978, "wspr_off byte");
_Static_assert(offsetof(struct settings, pad_j02r) == 979, "mode_cfg's last byte");

#define WSPR_CODE_BASE (MODE_WSPR_OFF_LO - 1)   /* code 1 = 1400 Hz, so 0 is free for the default */

static int in(int v, int lo, int hi)
{
    return v >= lo && v <= hi;
}

void mode_cfg_read(const struct settings *s, struct mode_cfg *c)
{
    c->ft8_slot = in(s->ft8_slot, 1, MODE_FT8_SLOTS - 1) ? s->ft8_slot : MODE_FT8_SLOT_AUTO;
    c->ft8_tries = in(s->ft8_cq_tries, MODE_FT8_TRIES_MIN, MODE_FT8_TRIES_MAX) ? s->ft8_cq_tries
                                                                               : MODE_FT8_TRIES_DEF;
    c->wspr_offset = in(s->wspr_off, 1, MODE_WSPR_OFF_HI - WSPR_CODE_BASE) ? WSPR_CODE_BASE + s->wspr_off
                                                                          : MODE_WSPR_OFF_DEF;
}

void mode_cfg_write(struct settings *s, const struct mode_cfg *c)
{
    s->ft8_slot = in(c->ft8_slot, MODE_FT8_SLOT_EVEN, MODE_FT8_SLOTS - 1) ? (uint8_t)c->ft8_slot : 0;
    s->ft8_cq_tries = in(c->ft8_tries, MODE_FT8_TRIES_MIN, MODE_FT8_TRIES_MAX) && c->ft8_tries != MODE_FT8_TRIES_DEF
                          ? (uint8_t)c->ft8_tries
                          : 0;
    s->wspr_off = in(c->wspr_offset, MODE_WSPR_OFF_LO, MODE_WSPR_OFF_HI) && c->wspr_offset != MODE_WSPR_OFF_DEF
                      ? (uint8_t)(c->wspr_offset - WSPR_CODE_BASE)
                      : 0;
    s->pad_j02r = 0;
}

void mode_cfg_load(struct mode_cfg *c)
{
    struct settings s;

    settings_get(&s);
    mode_cfg_read(&s, c);
}

void mode_cfg_store(const struct mode_cfg *c)
{
    struct settings s;

    settings_get(&s);
    mode_cfg_write(&s, c);
    settings_set(&s);
}

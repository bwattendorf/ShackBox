/* The settings a code plug channel's pick sets (app/cp_tune.c): the
 * operator's own come back when it is left, and only these are kept out of
 * the settings file while it is on. Nothing else is: a page's other
 * settings changed on a channel stay changed. One list for cp_tune.c and
 * settings.c (settings_set: a copy from before a pick or a leaving). */
#ifndef SETTINGS_OWN_H
#define SETTINGS_OWN_H

#include <stddef.h>
#include <stdint.h>
#include "lib.h"
#include "radio.h"
#include "settings.h"

#define F(f) { offsetof(struct settings, f), sizeof ((struct settings *)0)->f }
static const struct { uint16_t at, n; } own[] = {
    F(tone_mode), F(tone_ctcss), F(tone_dcs), F(tone_dcs_inv),
    F(dup_dir), F(split_on), F(dtx_on),
    F(dv_dmr_cc), F(dv_dmr_ts), F(dv_ysf_dgid), F(dv_p25_nac), F(dv_nxdn_ran), F(dv_m17_can),
    F(dvtx_dmr_tg), F(dvtx_dmr_contact), F(dvtx_dmr_cc), F(dvtx_ysf_dgid), F(dvtx_p25_nac), F(dvtx_p25_tg),
    F(dvtx_nxdn_ran), F(dvtx_nxdn_grp), F(dvtx_m17_can), F(dvtx_m17_dst),
    F(dv_ur), F(dv_r1), F(dv_r2),
    { offsetof(struct settings, vs_filter) + RADIO_FM, 1 },     /* FM's filter: a channel's width */
    F(cp_ch), F(cp_crc),
};
#undef F

static inline void put_own(struct settings *to, const struct settings *f)
{
    for (unsigned i = 0; i < sizeof own / sizeof own[0]; i++)
        memcpy((char *)to + own[i].at, (const char *)f + own[i].at, own[i].n);
}

#endif

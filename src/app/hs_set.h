/* The hotspot's settings, as MENU > DV GW > SETUP edits them (hs_set.c):
 * each field from the text typed, checked, into struct settings' hsx_*
 * bytes. Pure (no RTOS): tests/test_hs_set.c. The password is taken, never
 * given back: hs_set_text shows it as stars. */
#ifndef HS_SET_H
#define HS_SET_H

#include "settings.h"

enum hs_field {
    HSF_NET,            /* cycles: DExtra, DMR, YSF, M17 */
    HSF_SERVER,         /* the DMR master / YSF / M17 reflector: a host name or address */
    HSF_PORT,           /* 0 or "": the protocol's own */
    HSF_PASS,           /* DMR: the network's hotspot password (masked) */
    HSF_OPTS,           /* DMR: options (talk groups), as the network takes them */
    HSF_SLOT,           /* cycles: DMR network slot 2, 1 */
    HSF_CC,             /* cycles: colour code 1..15 */
    HSF_ESSID,          /* 0..99: the DMR hotspot ID's suffix */
    HSF_FREQ,           /* MHz, the simplex frequency told to the DMR network */
    HSF_MOD,            /* cycles: the M17 module A..Z */
    HSF_POS,            /* cycles: the position told to the DMR network, NONE (the default) or GPS */
    HSF_TG,             /* DMR: the talk group Network Terminal talks to (hsx_tg); "" none */
    HSF_N
};

/* a typed field (SERVER .. FREQ, TG) into @s: 0, or why not (shown) */
const char *hs_set_field(struct settings *s, int f, const char *text);
/* a cycling field (NET, SLOT, CC, MOD) to its next value */
void hs_set_next(struct settings *s, int f);
/* the field's value as shown ("DMR", "62031", "********" or "(none)") */
void hs_set_text(const struct settings *s, int f, char *out, int size);
/* the field's name on the key ("NET", "SERVER", ...) */
const char *hs_set_name(int f);
/* the position the DMR network is told (hbp.h hbp_config lat_e6, lon_e6):
 * the GPS's (@fix, @lat_e6, @lon_e6) only when the operator chose GPS
 * (hsx_pos exactly 1) and it has a fix; else 0, 0. 1 if it is the GPS's */
int hs_set_position(const struct settings *s, int fix, int32_t lat_e6, int32_t lon_e6,
                    int32_t *out_lat_e6, int32_t *out_lon_e6);
/* the network's name for hsx_net (0: DExtra) */
const char *hs_set_net_name(int net);

#endif

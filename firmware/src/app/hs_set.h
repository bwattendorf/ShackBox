/* The hotspot's settings, as MENU > DV > DV GW > SETUP edits them (hs_set.c):
 * each field from the text typed, checked, into struct settings' hsx_*
 * bytes. Pure (no RTOS): tests/test_hs_set.c. The password is taken, never
 * given back: hs_set_text shows it as stars. */
#ifndef HS_SET_H
#define HS_SET_H

#include "settings.h"
#include "hs_core.h"

#define HS_PARROT_TG 9990u               /* TG on an M17 link: talk to "#PARROT" */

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
    HSF_TG,             /* DMR: the talk group Network Terminal talks to (hsx_tg),
                           "9990P" a private call to that ID; "" none.
                           M17: 9990 calls the reflector's parrot */
    /* the RF side (SETUP's second page, "RF"): every one cycles */
    HSF_RF_DSTAR,       /* ON/OFF: the hotspot answers this RF mode (hsx_rf_modes' HSM_BIT) */
    HSF_RF_DMR,
    HSF_RF_YSF,
    HSF_RF_P25,
    HSF_RF_NXDN,
    HSF_RF_M17,
    HSF_RELAY,          /* ON/OFF: RF calls to the network (hsx_relay) */
    HSF_RFTX,           /* ON/OFF: network calls asked on the air (hsx_rf_tx; the bench lock still holds) */
    HSF_TXMODE,         /* the RF mode network calls go on the air in (hsx_tx_mode) */
    HSF_TOT,            /* the hotspot's own transmit time-out, 1 or 2 min (hsx_tot_min) */
    HSF_HANG,           /* the hang time, s (hsx_hang_s) */
    HSF_XCODE,          /* ON/OFF: other-codec calls transcoded (hsx_xcode, hs_xcode.h) */
    /* SETUP's third page, "LINKS": each cycles */
    HSF_RF_AUTO,        /* RF MODE, FIXED/AUTO: AUTO finds the handheld's mode (hsx_rf_auto, hs_tune.h) */
    HSF_LINKS,          /* NETWORKS, 1 to 3 at once (hsx_links, hs_nets.h) */
    HSF_POWER,          /* TX POWER, the hotspot's own ceiling, 1 % first (hsx_tx_pct; the page gives it to tx_guard) */
    HSF_FM,             /* FM IN, ON/OFF: a plain FM handheld's voice to the network (hs_fm.h; hsx_rf_modes' HSM_FM bit) */
    HSF_N
};
#define HSF_PAGE_N   12                 /* fields a SETUP page: NET from HSF_NET, RF from HSF_RF_FIRST; LINKS' four from HSF_LINKS_FIRST */
#define HSF_RF_FIRST HSF_RF_DSTAR
#define HSF_LINKS_FIRST HSF_RF_AUTO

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
/* 1: a tap on @f cycles it (hs_set_next); 0: it is typed (hs_set_field) */
int hs_set_cycles(int f);

/* The network @s has the hotspot on: HSN_DEXTRA (also for a value not
 * known), HSN_DMR, HSN_YSF, HSN_M17, HSN_P25 or HSN_NXDN */
int hs_set_net(const struct settings *s);

/* MENU > DV > DV GW's keys REFL, MOD and HOST: what each does on the network @net
 * (issue #105: they always opened D-STAR's fields). Only what the network
 * keeps is opened; a key it has nothing for says so. None of them links,
 * unlinks or changes RF TX. */
enum hs_key { HSK_REFL, HSK_MOD, HSK_HOST };
enum hs_key_does {
    HSD_NOTHING,        /* the network has no such thing: said */
    HSD_REF,            /* DExtra's reflector, typed: XRF and three digits (hs_ref) */
    HSD_REF_MOD,        /* DExtra's module, the next (hs_mod) */
    HSD_REF_HOST,       /* DExtra's host, typed (hs_host) */
    HSD_LIST,           /* the network's reflectors: DVDIR.BIN's list (dvdir_pick.h), a pick fills SETUP */
    HSD_TYPE,           /* SETUP's field *@field, typed */
    HSD_NEXT,           /* SETUP's field *@field, the next */
};
int hs_key_does(int net, int key, int *field);

/* What the hotspot task reads (hs_core.h's struct hs_cfg and the times):
 * the six RF bytes, each with its fixed value when out of range, as the
 * settings.h comments say. @on: LINK on; @unlocked: the bench lock open
 * (hotspot_tx.h). */
void hs_set_cfg(const struct settings *s, int on, int unlocked, struct hs_cfg *c);
/* hsx_tx_mode: HSM_* (P25 only with XCODE on: no P25 network, so its
 * calls come transcoded), else HSM_DMR */
int hs_set_tx_mode(const struct settings *s);
/* hsx_hang_s 1..20 as ms, else 3 s */
uint32_t hs_set_hang_ms(const struct settings *s);
/* hsx_tot_min 1..2 as seconds, else 2 min */
int hs_set_tot_s(const struct settings *s);

#endif

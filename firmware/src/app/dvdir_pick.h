/* DV GW SETUP's LIST page (hotspot_ui.c, dvdir_card.c): the pure part.
 * Which directory kinds (shackbox_dvdir.h SBX_DV_*) each NET shows and
 * which it can link, a directory entry turned into the SETUP fields as the
 * operator would type them, the file's first check, its credit and age.
 * Pure (no RTOS, no card, no library call): tests/test_dvdir_pick.c.
 * Never a password: the directory has none, and nothing here touches
 * hsx_pass (DMR passwords stay typed). */
#ifndef DVDIR_PICK_H
#define DVDIR_PICK_H

#include <stdint.h>
#include "settings.h"
#include "shackbox_dvdir.h"

#define DVDIR_FLAG_DVREF 0x01          /* header byte 5, bit 0: DVRef's data (docs/DVDIR_FORMAT.md) */

/* the NET SETUP shows (hs_set.h hs_set_net): hs_core.h HSN_DMR, HSN_YSF,
 * HSN_M17, HSN_P25, HSN_NXDN or, for anything else, HSN_DEXTRA */
int dvdir_pick_net(const struct settings *s);

/* the kinds the LIST shows for @net, as an sbx_dvdir_filter kind mask
 * (dvdir_pick.c's table, one row a kind): DMR: DMR masters and XLX (XLX
 * greyed: the DMR link logs in to a Homebrew master only) and talk
 * groups; YSF: YSF rooms and FCS rooms (FCS greyed: no FCS link yet);
 * M17: M17; DExtra: XRF and XLX (both link with the DExtra code), and
 * REF, DCS greyed (REF needs D-STAR registration, DCS has no open link);
 * P25: P25 reflectors; NXDN: NXDN reflectors */
uint32_t dvdir_pick_mask(int net);

/* 1 if an entry of @kind (with its @supported byte) can be picked on
 * @net; 0 shown greyed */
int dvdir_pick_ok(int net, int kind, int supported);

/* the SETUP fields a pick fills, as text, as the keyboard would take
 * them. DExtra: refl ("XRF757", hotspot_set_ref) and host
 * (hotspot_set_host); DMR, YSF, M17: host (HSF_SERVER) and port (HSF_PORT,
 * "" for the protocol's own), and M17 the module; a DMR talk group: the
 * TG (HSF_TG) only, on the master SETUP already has. NXDN: host, port and
 * the reflector's number, its talk group (HSF_TG). */
struct dvdir_fill {
    int dextra;                         /* 1: refl and host; 0: host and port */
    char refl[8];
    char host[40];
    char port[6];
    uint32_t tg;                        /* DMR: a talk group picked (HSF_TG only); 0 none */
    char mod;                           /* M17: the module 'A'..'Z' the directory gives; 0 kept */
    uint32_t nxdn_tg;                   /* NXDN: the reflector's number, 1..65535; 0 kept */
};

/* @e for @net into @f: 0, or why not (shown; nothing filled) */
const char *dvdir_pick_fill(int net, const struct sbx_dv_entry *e, struct dvdir_fill *f);

/* DMR, YSF, M17: @f into @s through hs_set_field (SERVER, then PORT), as
 * typing them does: 0, or why not (and @s unchanged). DExtra: "not here"
 * (the page calls hotspot_set_ref and hotspot_set_host). */
const char *dvdir_pick_apply(struct settings *s, const struct dvdir_fill *f);

/* DVDIR.BIN's bytes before the library opens them: 0 if the header reads
 * (magic, version 1, the count's bytes there), else why not */
const char *dvdir_pick_check(const uint8_t *data, uint32_t n);
/* 1 if the header says DVRef's data (show the credit) */
int dvdir_pick_dvref(const uint8_t *data, uint32_t n);

/* the LIST's search: 1 if @q is all digits (1..10 of them): a number
 * search (dvdir_pick_number_hit), else a name search (sbx_dvdir_filter) */
int dvdir_pick_is_number(const char *q);
/* 1 if @number's decimal digits contain @q ("234" in 12345) */
int dvdir_pick_number_hit(uint32_t number, const char *q);
/* the typed search @q into @out (@cap bytes with its NUL), cut at a whole
 * UTF-8 character: a kana search longer than the room is never left with
 * half a character (#107) */
void dvdir_pick_query(char *out, int cap, const char *q);

/* the file's age for the footer: "3 h", "2 d", "40 min"; "?" when either
 * time is 0 (not known) or it is from the future */
void dvdir_pick_age(uint32_t built_unix, uint32_t now_unix, char *out, int size);

/* why a row is greyed, for the page's words (tr() strings): DVG_OK
 * pickable; DVG_NO not linkable (the directory's supported byte not 1, or
 * not @net's kind); the rest a kind @net lists that ShackBox has no link
 * for (the table's) */
enum dvdir_grey { DVG_OK, DVG_NO, DVG_XLX_DMR, DVG_FCS, DVG_NOT_BUILT, DVG_REF_REG, DVG_DCS_NOPROTO };
int dvdir_pick_grey(int net, int kind, int supported);
/* 1 and *@n if @q is a room number typed whole: exactly five digits, not 0 */
int dvdir_pick_room(const char *q, uint32_t *n);

#endif

/* DV GW's SAVED list (#268): hotspot setups by name, each the network, its
 * server and what the network is told, in \SHACKBOX\CONFIG\HOTSETS.TXT. A
 * line each:
 *
 *     NAME|NET|SERVER|PORT|TG|MODULE|SLOT|CC|ESSID|HOST|OPTIONS
 *
 * NET as SETUP shows it (DMR, YSF, M17, P25, NXDN, DExtra); D-STAR's SERVER
 * is its reflector (XRF012) and HOST its host. Never in it: a password (they
 * are HOTSPOT.TXT's, a server each), the frequency, and everything of the
 * transmitter (RF TX, RELAY, the modes, the power), so that taking one puts
 * nothing on the air. Pure: tests/test_hs_save.c. */
#ifndef HS_SAVE_H
#define HS_SAVE_H

#include "settings.h"

#define HS_SAVED_MAX  12
#define HS_SAVED_NAME 16                /* characters */
#define HS_SAVED_FILE 3072              /* bytes of text, with the NUL */

struct hs_saved {
    char name[HS_SAVED_NAME + 1];
    char server[40], host[40], opts[64];
    uint32_t tg;                        /* as hsx_tg */
    uint16_t port;
    uint8_t net, mod, slot, cc, essid;
};

/* the setup @s has now, as @name (cut to length, '|' and control characters
 * left out): 0, or -1 no name or no server to save */
int hs_saved_take(const struct settings *s, const char *name, struct hs_saved *out);
/* @v into @s, each field checked as SETUP's typing is: 0, or why not with
 * @s as it was */
const char *hs_saved_use(struct settings *s, const struct hs_saved *v);
/* 1: @s is on @v's network, server and talk group or module now */
int hs_saved_is(const struct settings *s, const struct hs_saved *v);
/* the file's text into @out (HS_SAVED_MAX): how many; *@bad lines not read */
int hs_saved_read(const char *text, struct hs_saved *out, int *bad);
/* the text of @n: its length, or -1 when it does not fit */
int hs_saved_write(const struct hs_saved *v, int n, char *out, int size);
/* @v into the list, in place of the one of its name: the new count, or -1 full */
int hs_saved_put(struct hs_saved *list, int n, const struct hs_saved *v);
/* "DMR  3102.master...  TG 91" for the list */
void hs_saved_text(const struct hs_saved *v, char *out, int size);

#endif

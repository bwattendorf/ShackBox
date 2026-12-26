/* Which server a DMR password is for (docs/HOTSPOT_AUTO.md): a login sends
 * a salted SHA-256 of it, which its receiver can try passwords against, so
 * no server gets one of a password that was not written for it.
 *
 * HOTSPOT.TXT's DMR_PASSWORD@server= is that server's, on any network. The
 * other two, DMR_PASSWORD= and the one typed in SETUP, are network 1's
 * alone, and of one server: the one it was typed for, or first logged in
 * to with as network 1; in a settings file of before this, the server that
 * file has (so it goes on working as it is; one typed there and SERVER
 * since at a YSF, M17, P25 or NXDN reflector must be typed again). Network 1 moved to another server:
 * neither goes there, and both are good again when it comes back.
 *
 * Settings 912..920 (settings.h) keep it: hsx_pass_srv, hsx_card_srv the
 * server's fingerprint (0 not bound yet), hsx_host_net the network SERVER
 * was set for (0 not known: a file of before). No password is in them. */
#ifndef HS_PASS_H
#define HS_PASS_H

#include "settings.h"

enum { PWF_NONE, PWF_OWN, PWF_CARD, PWF_TYPED };        /* whose password it is */

/* SERVER as a fingerprint (any case), never 0 or 1 */
uint32_t hs_pass_server(const char *host);
/* before SERVER becomes @to (network @net, HSN_* or 0): an older file's
 * passwords are bound to the server they were used with */
void hs_pass_moving(struct settings *s, const char *to, int net);
/* before NET changes: the network SERVER was set for is kept */
void hs_pass_net_moving(struct settings *s);
/* a password typed: the present SERVER's */
void hs_pass_typed(struct settings *s);
/* the server @srv (hs_pass_server) took the password of @from (PWF_CARD,
 * PWF_TYPED), not bound yet: it is that server's from now on. 1 if @s
 * changed (not if SERVER has moved since) */
int hs_pass_used(struct settings *s, uint32_t srv, int from);
struct hs_pass_got {
    char pass[25];                      /* "" none: no login */
    uint8_t from;                       /* PWF_* */
    uint8_t bind;                       /* not bound yet: hs_pass_used once a server took it */
    uint32_t srv;
    const char *why;                    /* "" or why there is none */
};
/* the password for @s's SERVER on network @link (0: SETUP's); @own
 * hs_card_dmr_own's, @card hs_card_dmr_plain's (0 none, "" one that could
 * not be taken: no login). Wipe @g once done with it */
void hs_pass_pick(const struct settings *s, int link, const char *own, const char *card, struct hs_pass_got *g);

/* the reasons (the page has them in its own language: compare the pointer) */
extern const char hs_pass_no_net[], hs_pass_no_server[], hs_pass_no_pass[];

#endif

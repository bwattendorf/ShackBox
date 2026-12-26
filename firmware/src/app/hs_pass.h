/* Which server a DMR password is for (docs/HOTSPOT_AUTO.md): a login sends
 * a salted SHA-256 of it, which its receiver can try passwords against, so
 * no server gets one of a password that was not written for it.
 *
 * HOTSPOT.TXT's DMR_PASSWORD@server= is that server's, on any network. The
 * other two, DMR_PASSWORD= and the one typed in SETUP, are network 1's
 * alone, and of one server, its name and its port: the one it was typed
 * for, or the first one a login with it is SENT to as network 1, taken or
 * refused (a server that refuses it has had it all the same); in a
 * settings file of before this, the server that file has (so it goes on
 * working as it is; one typed there and SERVER since at a YSF, M17, P25 or
 * NXDN reflector must be typed again). Network 1 moved to another server:
 * neither goes there, and both are good again when it comes back.
 *
 * Settings 912..920 (settings.h) keep it: hsx_pass_srv, hsx_card_srv the
 * server's fingerprint (0 not bound yet; an odd one: typed for that server
 * and never sent, so it follows a change of PORT alone), hsx_host_net the
 * network SERVER was set for (0 not known: a file of before). No password
 * is in them. */
#ifndef HS_PASS_H
#define HS_PASS_H

#include "settings.h"

enum { PWF_NONE, PWF_OWN, PWF_CARD, PWF_TYPED };        /* whose password it is */

/* SERVER (any case) and PORT (0: the network's own, or REFLECT.CSV's for a
 * bare name) as a fingerprint: even, never 0 */
uint32_t hs_pass_server(const char *host, int port);
/* before SERVER becomes @to, @port (network @net, HSN_* or 0): an older
 * file's passwords are bound to the server they were used with */
void hs_pass_moving(struct settings *s, const char *to, int port, int net);
/* before NET changes: the network SERVER was set for is kept */
void hs_pass_net_moving(struct settings *s);
/* a password typed: the present SERVER's */
void hs_pass_typed(struct settings *s);
/* a login with the password of @from (PWF_CARD, PWF_TYPED) is about to go to
 * the server @srv (hs_pass_server): it is that server's from now on. 1 it
 * may go; 0 not: it is another's already. *@changed: @s was */
int hs_pass_sending(struct settings *s, uint32_t srv, int from, int *changed);
#define HS_PASS_MIN 4                   /* characters: a shorter one the log could not hide (log.h LOG_SECRET_MIN): not used */
struct hs_pass_got {
    char pass[25];                      /* "" none: no login */
    uint8_t from;                       /* PWF_* */
    uint8_t bind;                       /* never sent yet: hs_pass_sending before it is */
    uint32_t srv;
    const char *why;                    /* "" or why there is none */
};
/* the password for @s's SERVER on network @link (0: SETUP's); @own
 * hs_card_dmr_own's, @card hs_card_dmr_plain's (0 none, "" one that could
 * not be taken: no login). Wipe @g once done with it */
void hs_pass_pick(const struct settings *s, int link, const char *own, const char *card, struct hs_pass_got *g);

/* the reasons (the page has them in its own language: compare the pointer) */
extern const char hs_pass_no_net[], hs_pass_no_server[], hs_pass_no_pass[], hs_pass_short[];

#endif

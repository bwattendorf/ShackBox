/* The web page's login sessions (web.c, docs/WEB_LOGIN.md). A POST
 * /login with the console password makes a session here; its token goes
 * to the browser as an HttpOnly cookie (sbxauth) and authorises its
 * later requests, so the password never travels in a URL, a log line or
 * the page source (web-audit M1). A few live at once (several browsers),
 * each for WEB_SESS_TTL_MS; a new one takes a free slot, else the oldest.
 *
 * Pure: no SimpleLink, the caller passes the NWP's random bytes and the
 * tick time. Host tested (tests/test_web_sess.c). */
#ifndef WEB_SESS_H
#define WEB_SESS_H

#include <stdint.h>

#define WEB_SESS_TOK_HEX 32             /* 16 random bytes as hex */
#define WEB_SESS_COOKIE  "sbxauth"      /* the cookie's name */

/* every session forgotten (called when the console password changes and
 * when the module stops: no session outlives the password it was made
 * under) */
void web_sess_reset(void);

/* a new session from the 16 random bytes at @rnd, living from @now; its
 * token (WEB_SESS_TOK_HEX hex characters) into @out (@size with the NUL).
 * 1, or 0 if @out is too small (then @out is left a NUL). */
int web_sess_new(const uint8_t *rnd, uint32_t now, char *out, int size);

/* 1 if @cookie (a Cookie header's value, 0 if none) names a session that
 * is still live at @now (within WEB_SESS_TTL_MS of when it was made). The
 * token is compared in a time that does not depend on where it differs. */
int web_sess_ok(const char *cookie, uint32_t now);

#endif

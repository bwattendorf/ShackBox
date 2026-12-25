/* Who may use the radio's web page and network console (web.c, netcon.c):
 * the checks that keep a web page in a browser on the same network (any
 * site the operator happens to visit) from driving the radio. No
 * SimpleLink: host tested (tests/test_web_guard.c).
 *
 *   - A request's Host must name the radio as a browser on the network
 *     reaches it: an IPv4 address, NAME.local (or a home network's .lan,
 *     .home, .home.arpa, .internal, .localdomain), or a name without a dot.
 *     Any other (evil.example) is a DNS rebinding: a site whose name now
 *     points at the radio, its script reading the answers as its own.
 *   - A request that controls the radio, or reads what it hears, must
 *     come from the radio's own page: Sec-Fetch-Site same-origin (or
 *     none: typed into the address bar), and an Origin, when sent, of the
 *     same host. A browser sends them and a page cannot forge them; tools
 *     (curl, ic705_update.py) send neither and are let through.
 *   - A password compared in a time that does not depend on where the
 *     first wrong character is.
 *   - On port 7050 (netcon.c), a client whose first line is an HTTP
 *     request: a browser sent there by a page (a POST's body would be
 *     taken for console commands). */
#ifndef WEB_GUARD_H
#define WEB_GUARD_H

/* each value as header() gives it: up to the end of its line ("\r" or
 * "\n" or the text's end); 0 when the header is not there */

/* 1 if @host may name the radio (0: no Host, an HTTP/1.0 tool: may) */
int web_guard_host_ok(const char *host);

/* 1 if a request with these headers comes from the radio's own page or
 * from a tool that is no browser */
int web_guard_same_origin(const char *host, const char *origin, const char *fetch_site);

/* 1 if the web page's data and the network console may be used at all:
 * only once a console password (@secret, CONSOLE_PASSWORD in WIFI.TXT)
 * is set (Bruce, 2026-12-22; cloud/web-audit H2). Without one, nobody on
 * the network reads the screen or audio, or drives the radio. */
int web_guard_open(const char *secret);

/* 1 if @typed is @secret (both NUL-ended), in a time that depends only on
 * their lengths */
int web_guard_secret_eq(const char *typed, const char *secret);

/* 1 if the @n bytes at @p start as an HTTP request line ("GET /x HTTP/1.1":
 * a method in capitals, " HTTP/" before the line's end) */
int web_guard_http_line(const char *p, int n);

/* a Cookie header's value as header() gives it (@cookie, 0 if none): the
 * value of the pair named @name, NUL-ended in @out (@size with the NUL).
 * 1 if it is there and fits, else 0 and @out is left a NUL. The name is
 * matched whole ("sbxauth" is not "xsbxauth"); a value runs to the next
 * ';' or the line's end. */
int web_guard_cookie(const char *cookie, const char *name, char *out, int size);

/* The login throttle (cloud/b4-review-web finding 2). After a wrong console
 * password the server refuses the NEXT password check for a growing time
 * (backoff), so guessing a weak password is slowed further with each wrong
 * guess. A browser that is already logged in is authorised by its session
 * cookie, checked in web.c BEFORE this throttle, so it is never delayed:
 * this governs only password checks, not cookie-authorised requests. web.c
 * keeps one struct and passes the current time in; times are in
 * milliseconds from a free-running tick (wrap handled by unsigned
 * subtraction). This is global, not per-client, so a strong console
 * password is the real defence (see docs/MANUAL.md). */
#define WEB_THROTTLE_BASE_MS  1000u     /* the wait after the first wrong guess */
#define WEB_THROTTLE_MAX_MS   60000u    /* the wait never grows past this */
#define WEB_THROTTLE_FAILS_MAX 32u      /* the count stops growing here */

struct web_throttle {
    unsigned last_ms;   /* when the last wrong guess was */
    unsigned fails;     /* consecutive wrong guesses since the last success */
};

/* the backoff wait, in ms, after @fails consecutive wrong guesses: 0 for
 * none, then WEB_THROTTLE_BASE_MS doubling each guess, capped at
 * WEB_THROTTLE_MAX_MS (never overflows) */
unsigned web_throttle_wait(unsigned fails);

/* 1 if a password check is allowed at @now (ms), 0 while still inside the
 * backoff that followed the last wrong guess; always 1 when none is recorded */
int web_throttle_allow(const struct web_throttle *t, unsigned now);

/* record a wrong guess at @now: the count grows and so does the next wait */
void web_throttle_fail(struct web_throttle *t, unsigned now);

/* a right guess (or any success): clear the backoff and the count */
void web_throttle_ok(struct web_throttle *t);

/* The per-browser page token (cloud/b4-review-web finding 3). Build the
 * 32-bit token from 4 true-random bytes, little-endian, using ALL the bits
 * (the top bit is NOT masked); a would-be 0 becomes 1 so the token is never
 * 0. web.c draws the bytes from the NWP's TRNG and issues NO token at all
 * (no stream, 500) when that draw fails, rather than a guessable fallback. */
unsigned web_token_from(const unsigned char r[4]);

#endif

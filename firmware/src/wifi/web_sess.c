/* web_sess.h */
#include "web_sess.h"
#include "web_guard.h"

#define WEB_SESS_N       4                      /* sessions live at once */
#define WEB_SESS_TTL_MS  (8u * 60 * 60 * 1000)  /* a session lasts 8 hours */

static struct {
    char tok[WEB_SESS_TOK_HEX + 1];
    uint32_t at;                        /* now_ms() when it was made */
    int used;
} sess[WEB_SESS_N];

void web_sess_reset(void)
{
    for (int i = 0; i < WEB_SESS_N; i++) {
        sess[i].used = 0;
        sess[i].at = 0;
        sess[i].tok[0] = 0;
    }
}

int web_sess_new(const uint8_t *rnd, uint32_t now, char *out, int size)
{
    static const char hex[] = "0123456789abcdef";
    int slot = 0;

    if (size <= WEB_SESS_TOK_HEX) {
        if (size > 0)
            out[0] = 0;
        return 0;
    }
    for (int i = 0; i < 16; i++) {
        out[2 * i] = hex[rnd[i] >> 4];
        out[2 * i + 1] = hex[rnd[i] & 15];
    }
    out[WEB_SESS_TOK_HEX] = 0;
    /* a free slot, else the oldest (the largest now - at) */
    for (int i = 0; i < WEB_SESS_N; i++) {
        if (!sess[i].used) {
            slot = i;
            break;
        }
        if (now - sess[i].at > now - sess[slot].at)
            slot = i;
    }
    for (int i = 0; i <= WEB_SESS_TOK_HEX; i++)
        sess[slot].tok[i] = out[i];
    sess[slot].at = now;
    sess[slot].used = 1;
    return 1;
}

int web_sess_ok(const char *cookie, uint32_t now)
{
    char tok[WEB_SESS_TOK_HEX + 1];

    if (!cookie || !web_guard_cookie(cookie, WEB_SESS_COOKIE, tok, sizeof tok))
        return 0;
    for (int i = 0; i < WEB_SESS_N; i++)
        if (sess[i].used && now - sess[i].at < WEB_SESS_TTL_MS &&
            web_guard_secret_eq(tok, sess[i].tok))
            return 1;
    return 0;
}

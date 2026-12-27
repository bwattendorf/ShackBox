/* CW keyer memories: see kmem.h */
#include "kmem.h"
#include "lib.h"
#include "cw_key.h"
#include "radio.h"
#include "tx_guard.h"

int kmem_parse(const char *text, int n, int *bad)
{
    int taken = 0, start = 0;
    char t[KMEM_LEN + 1];

    *bad = 0;
    for (int i = 0; i <= n; i++) {
        int len, m;

        if (i < n && text[i] != '\n' && text[i] != '\r')
            continue;
        len = i - start;
        while (len > 0 && text[start + len - 1] == ' ')
            len--;
        if (len > 0 && text[start] != '#') {
            m = text[start] - '1';
            if (len < 2 || m < 0 || m >= KMEM_N || text[start + 1] != '=' || len - 2 >= (int)sizeof t) {
                (*bad)++;
            } else {
                memcpy(t, text + start + 2, (unsigned)(len - 2));
                t[len - 2] = 0;
                if (sbx_kmem_set(m, t))
                    (*bad)++;
                else
                    taken++;
            }
        }
        start = i + 1;
    }
    return taken;
}

int kmem_format(char *out, int cap)
{
    static const char head[] = "# ShackBox CW keyer memories: N=text, fields {MYCALL} {CALL} {RST} {NR}\n";
    char t[KMEM_LEN + 1];
    int n = (int)sizeof head - 1;

    if (n >= cap)
        return -1;
    memcpy(out, head, (unsigned)n);
    for (int i = 0; i < KMEM_N; i++) {
        int len;

        if (sbx_kmem_get(i, t, sizeof t) < 0)
            t[0] = 0;
        len = (int)strlen(t);
        if (n + len + 3 >= cap)
            return -1;
        out[n++] = (char)('1' + i);
        out[n++] = '=';
        memcpy(out + n, t, (unsigned)len);
        n += len;
        out[n++] = '\n';
    }
    out[n] = 0;
    return n;
}

int kmem_text(int i, const struct sbx_kmem_ctx *c, int cut, char *out, int cap)
{
    if (i < 0 || i >= KMEM_N || !c || !out || cap < 1)
        return -5;
    return sbx_kmem_expand(i, c, cut, out, cap);
}

/* the last SEND (kmem_tx_why) */
static struct {
    int any;                            /* one since kmem_tx_clear */
    int answer;                         /* kmem_send's */
    unsigned refusals;                  /* tx_guard's of TXG_SRC_CW before it */
} last;

/* kmem_send's answer @r kept for the TX line, @before tx_guard's refusals
 * of CW before it; @r returned. A second tap while the first message
 * waits or goes out is refused (cw_key: one at a time): the line keeps
 * the first's "sending" (cw_key_busy only reads) */
static int remember(int r, unsigned before)
{
    if (!(r == TXG_LOCKED && cw_key_busy() && last.any && last.answer == TXG_OK)) {
        last.refusals = before;
        last.answer = r;
        last.any = 1;
    }
    return r;
}

/* the text in @out: its length (@cap if not ended within it), -3 none */
static int text_len(const char *out, int cap)
{
    int n = 0;

    if (!out || cap < 1 || !out[0])
        return -3;
    while (n < cap && out[n])
        n++;
    return n;
}

int kmem_send(int i, const struct sbx_kmem_ctx *c, int cut, int wpm, int mode, char *out, int cap)
{
    int why;
    /* counted before the request: the radio task may refuse it at once */
    unsigned before = tx_guard_refusals(TXG_SRC_CW, &why);
    /* a memory filled in, or (KMEM_SEND_TEXT) a text already made in @out */
    int n = i == KMEM_SEND_TEXT ? text_len(out, cap) : kmem_text(i, c, cut, out, cap);

    if (n < 0 || n >= cap)
        return remember(n < 0 ? n : -5, before);    /* never half a message */
    if (n > KMEM_SEND_MAX)
        return remember(KMEM_TOO_LONG, before);     /* more than cw_key takes: said so, nothing asked */
    if (!tx_guard_enabled()) {
        remember(TXG_TX_OFF, before);
        return TXG_TX_OFF;              /* the master switch first */
    }
    /* CW's one way out (drivers/cw_key.h): Transmit OFF refused there
       too, then radio_tx_ask(CW_KEY_ASK_S, TXG_SRC_CW) only */
    return remember(cw_key_send(out, wpm, mode), before);
}

int kmem_locked_why(int wpm)
{
    return wpm < CW_KEY_WPM_MIN || wpm > CW_KEY_WPM_MAX ? KMEM_LOCKED_SPEED : KMEM_LOCKED_BUSY;
}

int kmem_send_note(int r, int wpm)
{
    if (r == TXG_OK)
        return KMEM_NOTE_SENT;
    if (r == TXG_TX_OFF)
        return KMEM_NOTE_OFF;
    if (r == KMEM_TOO_LONG)
        return KMEM_NOTE_TOOLONG;
    if (r < 0)                          /* kmem_text's error: the memory not filled in */
        return KMEM_NOTE_BAD;
    if (r == TXG_NO_MODE || r == TXG_RX_ONLY || r == TXG_RX_PAGE)
        return KMEM_NOTE_NOMODE;
    if (r == TXG_LOCKED)
        return kmem_locked_why(wpm) == KMEM_LOCKED_SPEED ? KMEM_NOTE_SPEED : KMEM_NOTE_BUSY;
    return KMEM_NOTE_REFUSED;           /* another tx_guard reason: the KEYER page says which */
}

int kmem_tx_why(void)
{
    int why;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;
    if (!last.any)
        return KMEM_TX_NONE;
    if (last.answer != TXG_OK)
        return last.answer;
    if (tx_guard_refusals(TXG_SRC_CW, &why) != last.refusals)
        return why;                     /* the radio task's tx_guard said no */
    return cw_key_busy() ? TXG_OK : KMEM_TX_NONE;
}

void kmem_tx_clear(void)
{
    memset(&last, 0, sizeof last);
}

int kmem_wpm(void)
{
    return radio_key.wpm;
}

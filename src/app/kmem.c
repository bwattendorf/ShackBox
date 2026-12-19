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

int kmem_send(int i, const struct sbx_kmem_ctx *c, int cut, int wpm, int mode, char *out, int cap)
{
    int n = kmem_text(i, c, cut, out, cap);

    if (n < 0)
        return n;                       /* never half a message */
    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    /* CW's one way out (drivers/cw_key.h): Transmit OFF refused there
       too, then radio_tx_ask(CW_KEY_ASK_S, TXG_SRC_CW) only */
    return cw_key_send(out, wpm, mode);
}

int kmem_wpm(void)
{
    return radio_key.wpm;
}

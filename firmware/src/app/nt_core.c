/* Network Terminal mode's decisions: see nt_core.h */
#include "lib.h"
#include "hs_core.h"
#include "nt_core.h"

const char *nt_why_text(int why)
{
    static const char *const t[NTW_N] = {
        "", "Terminal is off", "Terminal TX locked (netterm unlock)", "Transmit is OFF (SET > Function)",
        "not linked", "no My Call (SET > My Station)", "no DMR ID (SET > My Station)",
        "no talk group (DV GW SETUP TG)", "no published network format", "time-out (3 min)",
        "no microphone audio from the DSP", "no memory for Terminal", "the radio is transmitting",
        "AllStar has the PTT: END it first",
    };

    return why >= 0 && why < NTW_N ? t[why] : "?";
}

int nt_codec_of_net(int net)
{
    switch (net) {
    case HSN_DEXTRA: return HSC_DSTAR;
    case HSN_DMR:
    case HSN_YSF: return HSC_AMBE2;
    case HSN_M17: return HSC_C2;
    default: return HSC_NONE;           /* P25, NXDN: no network format published */
    }
}

int nt_frame_len(int codec)
{
    return codec == HSC_AMBE2 || codec == HSC_DSTAR ? 9 : codec == HSC_C2 ? 8 : 0;
}

void nt_core_init(struct nt_core *c)
{
    memset(c, 0, sizeof *c);
}

int nt_may_talk(const struct nt_core *c, int tx_enabled, const struct nt_ctx *x)
{
    if (!c->on)
        return NTW_OFF;
    if (!c->unlocked)
        return NTW_LOCKED;
    if (!tx_enabled)
        return NTW_TX_OFF;
    if (x->rf_on)
        return NTW_RF_BUSY;
    if (nt_codec_of_net(x->net) == HSC_NONE)
        return NTW_NO_FORMAT;
    if (!x->call[0])
        return NTW_NO_CALL;
    if (x->net == HSN_DMR && !hs_dmr_id_ok(x->dmr_id))
        return NTW_NO_DMR_ID;
    if (x->net == HSN_DMR && !hs_dmr_id_ok(x->tg))
        return NTW_NO_TG;
    if (!x->linked)
        return NTW_NO_LINK;
    return NTW_OK;
}

static int stop(struct nt_core *c, int why)
{
    c->talking = 0;
    c->why = (uint8_t)why;
    return NTA_STOP;
}

int nt_core_ptt(struct nt_core *c, int down, uint32_t now, int tx_enabled, const struct nt_ctx *x)
{
    int why;

    if (!down)
        return c->talking ? stop(c, NTW_OK) : NTA_NONE;
    if (c->talking)
        return NTA_NONE;
    why = nt_may_talk(c, tx_enabled, x);
    c->why = (uint8_t)why;
    if (why != NTW_OK) {
        c->refused++;
        return NTA_NONE;
    }
    c->talking = 1;
    c->start_ms = c->mic_ms = now;
    c->talks++;
    return NTA_START;
}

void nt_core_mic(struct nt_core *c, uint32_t now)
{
    c->mic_ms = now;
}

int nt_core_tick(struct nt_core *c, uint32_t now, int tx_enabled, const struct nt_ctx *x)
{
    int why;

    if (!c->talking)
        return NTA_NONE;
    if (now - c->start_ms >= NT_TALK_MAX_MS) {
        c->timeouts++;
        return stop(c, NTW_TIMEOUT);
    }
    if (now - c->mic_ms >= NT_NO_MIC_MS)
        return stop(c, NTW_NO_MIC);
    why = nt_may_talk(c, tx_enabled, x);
    return why == NTW_OK ? NTA_NONE : stop(c, why);
}

static int low(int c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}

/* the line at @s (@n bytes, to its end) into @e: 1 a DMR_PASSWORD line, 0
 * another. "DMR_PASSWORD=" names no server, "DMR_PASSWORD@host=" is that
 * one's. A value not to be taken leaves e->pass "" and e->bad 1 */
static int pass_line(const char *s, int n, struct nt_pass *e)
{
    static const char key[] = "DMR_PASSWORD";
    int i = 0, k = 0, v, h = 0;

    memset(e, 0, sizeof *e);
    while (i < n && (s[i] == ' ' || s[i] == '\t'))
        i++;
    while (key[k] && i < n && s[i] == key[k])
        i++, k++;
    if (key[k])
        return 0;
    if (i < n && s[i] == '@') {
        for (i++; i < n && s[i] != '=' && s[i] != ' ' && s[i] != '\t'; i++) {
            if (h >= (int)sizeof e->host - 1)
                return 0;               /* no such server name */
            e->host[h++] = (char)low(s[i]);
        }
        if (!h)
            return 0;
    }
    while (i < n && (s[i] == ' ' || s[i] == '\t'))
        i++;
    if (i >= n || s[i] != '=')
        return 0;
    i++;
    while (i < n && s[i] == ' ')
        i++;
    while (n > i && s[n - 1] == ' ')
        n--;
    v = n - i;
    e->bad = v >= (int)sizeof e->pass;
    for (int j = 0; j < v && !e->bad; j++)
        e->bad = (unsigned char)s[i + j] < ' ' || s[i + j] == 127;
    if (!e->bad)
        memcpy(e->pass, s + i, (unsigned)v);
    return 1;
}

int nt_card_pass(const char *text, int n, struct nt_pass *out, int max)
{
    int got = 0;

    for (int at = 0; at < n;) {
        int e = at, len, i;
        struct nt_pass one;

        while (e < n && text[e] != '\n')
            e++;
        len = e - at;
        if (len && text[at + len - 1] == '\r')
            len--;
        if (pass_line(text + at, len, &one)) {
            for (i = 0; i < got && strcmp(out[i].host, one.host); i++)
                ;
            if (i < max && (one.pass[0] || one.bad || i < got)) {   /* the last line for a server wins */
                out[i] = one;
                got += i == got;
            }
        }
        memset(&one, 0, sizeof one);
        at = e + 1;
    }
    return got;
}

static int add(char *out, int size, int at, const char *s, int n)
{
    if (at < 0 || n > size - 1 - at)
        return -1;
    memcpy(out + at, s, (unsigned)n);
    return at + n;
}

/* "DMR_PASSWORD@host=pass" and the line's end */
static int add_line(char *out, int size, int at, const char *host, const char *pass, const char *eol)
{
    at = add(out, size, at, "DMR_PASSWORD@", 13);
    at = add(out, size, at, host, (int)strlen(host));
    at = add(out, size, at, "=", 1);
    at = add(out, size, at, pass, (int)strlen(pass));
    return add(out, size, at, eol, (int)strlen(eol));
}

int nt_card_pass_put(const char *in, int n, const char *host, const char *pass, char *out, int size)
{
    struct nt_pass one;
    char want[sizeof one.host], line[96];
    const char *eol = "\r\n";
    int w = 0, at = 0, put = !pass[0], len;

    if (size < 1)
        return -1;
    memset(out, 0, (unsigned)size);
    for (; host[w] && w < (int)sizeof want - 1; w++)
        want[w] = (char)low(host[w]);
    want[w] = 0;
    if (!w || host[w])
        return -1;
    if (pass[0]) {                      /* read back as it was typed, or not written */
        len = add_line(line, sizeof line, 0, want, pass, "");
        w = len > 0 && pass_line(line, len, &one) && !one.bad && !strcmp(one.host, want) && !strcmp(one.pass, pass);
        memset(line, 0, sizeof line);
        memset(&one, 0, sizeof one);
        if (!w)
            return -1;
    }
    for (int i = 0; i < n; i++)
        if (in[i] == '\n') {            /* the file's own line ends */
            eol = i && in[i - 1] == '\r' ? "\r\n" : "\n";
            break;
        }
    for (int i = 0, e; i < n; i = e) {
        int own;

        for (e = i; e < n && in[e] != '\n'; e++)
            ;
        len = e - i;
        e += e < n;
        if (len && in[i + len - 1] == '\r')
            len--;
        own = pass_line(in + i, len, &one) && !strcmp(one.host, want);
        memset(&one, 0, sizeof one);
        if (!own)
            at = add(out, size, at, in + i, e - i);
        else if (!put)
            at = add_line(out, size, at, want, pass, eol), put = 1;
    }
    if (!put) {
        if (at > 0 && out[at - 1] != '\n')
            at = add(out, size, at, eol, (int)strlen(eol));
        at = add_line(out, size, at, want, pass, eol);
    }
    if (at < 0)
        memset(out, 0, (unsigned)size);
    return at;
}

const char *nt_pass_for(const struct nt_pass *t, int n, const char *host)
{
    for (int i = 0; i < n; i++) {
        int k = 0;

        while (t[i].host[k] && t[i].host[k] == low(host[k]))
            k++;
        if (!t[i].host[k] && !host[k] && (t[i].host[0] || t[i].pass[0] || t[i].bad))
            return t[i].pass;
    }
    return 0;
}

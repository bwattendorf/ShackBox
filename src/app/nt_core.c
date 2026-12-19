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

/* the line at @s (@n bytes, to its end): its DMR_PASSWORD= value, as nt_card_pass */
static int pass_line(const char *s, int n, char *out, int cap)
{
    static const char key[] = "DMR_PASSWORD";
    int i = 0, k = 0, v;

    while (i < n && (s[i] == ' ' || s[i] == '\t'))
        i++;
    while (key[k] && i < n && s[i] == key[k])
        i++, k++;
    if (key[k])
        return 0;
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
    if (v >= cap)
        return -1;
    for (int j = 0; j < v; j++)
        if ((unsigned char)s[i + j] < ' ' || s[i + j] == 127)
            return -1;
    memcpy(out, s + i, (unsigned)v);
    out[v] = 0;
    return v;
}

int nt_card_pass(const char *text, int n, char *out, int cap)
{
    int got = 0;

    if (cap > 0)
        out[0] = 0;
    for (int at = 0; at < n;) {
        int e = at, len, r;

        while (e < n && text[e] != '\n')
            e++;
        len = e - at;
        if (len && text[at + len - 1] == '\r')
            len--;
        r = pass_line(text + at, len, out, cap);
        if (r < 0) {
            if (cap > 0)
                out[0] = 0;
            return -1;
        }
        if (r > 0)
            got = r;
        at = e + 1;
    }
    return got;
}

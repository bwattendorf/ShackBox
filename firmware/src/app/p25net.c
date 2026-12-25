/* The P25 reflector link: see p25net.h. A thin shim over the Rust session
 * (sbx_p25_*); the state lives in the library, so this file keeps only the
 * last callsign, to restart the session when it changes. */
#include "lib.h"
#include "p25net.h"

static char cur_call[12];               /* the callsign the session was started with */
static int started;

static const char *why_text(int why)
{
    switch (why) {
    case SBX_HSN_WHY_NO_ANSWER: return "no answer from the reflector";
    case SBX_HSN_WHY_SILENT:    return "link lost (reflector went silent)";
    case SBX_HSN_WHY_REFUSED:   return "the reflector refused the link";
    default:                    return "";
    }
}

void p25net_configure(const char *call, int want, const char **why)
{
    *why = "";
    if (!call || !call[0]) {
        if (started)
            sbx_p25_want(0);
        *why = "no My Call (SET > My Station)";
        return;
    }
    if (!started || strcmp(cur_call, call)) {
        if (sbx_p25_start(call) != 0) {
            if (started)
                sbx_p25_want(0);
            *why = "My Call is not a valid callsign";
            return;
        }
        format(cur_call, sizeof cur_call, "%s", call);
        started = 1;
    }
    sbx_p25_want(want ? 1 : 0);
}

int p25net_step(uint32_t now, int net_ok, uint8_t *out, int cap)
{
    return started ? sbx_p25_step(now, net_ok, out, cap) : 0;
}

int p25net_in(uint32_t now, const uint8_t *p, int n, struct sbx_hsn_event *ev)
{
    if (ev)
        memset(ev, 0, sizeof *ev);
    return started ? sbx_p25_on_packet(now, p, n, ev) : SBX_HSN_JUNK;
}

int p25net_close(uint8_t *out, int cap)
{
    if (!started)
        return 0;
    sbx_p25_want(0);
    /* the unlink is state-driven, not time-driven: now is unused by it */
    return sbx_p25_step(0, 1, out, cap);
}

int p25net_state(void)
{
    if (!started)
        return P25N_OFF;
    switch (sbx_p25_state()) {
    case SBX_HSN_OFF:     return P25N_OFF;
    case SBX_HSN_UP:      return P25N_LINKED;
    case SBX_HSN_WAITING:
    case SBX_HSN_GAVEUP:  return P25N_WAITING;
    default:              return P25N_LINKING;
    }
}

const char *p25net_why_text(void)
{
    return started ? why_text(sbx_p25_why()) : "";
}

uint32_t p25net_polls(void)
{
    struct sbx_hsn_counters c;

    if (!started)
        return 0;
    sbx_p25_counters(&c);
    return c.keepalives;
}

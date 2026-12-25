/* The NXDN reflector link: see nxdnnet.h. A thin shim over the Rust
 * session (sbx_nxdn_*); the state lives in the library, so this file keeps
 * only the last callsign and talk group, to restart the session when
 * either changes. */
#include "lib.h"
#include "nxdnnet.h"

static char cur_call[12];
static uint32_t cur_tg;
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

void nxdnnet_configure(const char *call, uint32_t tg, int want, const char **why)
{
    *why = "";
    if (!call || !call[0]) {
        if (started)
            sbx_nxdn_want(0);
        *why = "no My Call (SET > My Station)";
        return;
    }
    if (tg < 1 || tg > 65535) {
        if (started)
            sbx_nxdn_want(0);
        *why = "no talk group (DV GW SETUP TG, 1..65535)";
        return;
    }
    if (!started || tg != cur_tg || strcmp(cur_call, call)) {
        if (sbx_nxdn_start(call, (uint16_t)tg) != 0) {
            if (started)
                sbx_nxdn_want(0);
            *why = "My Call is not a valid callsign";
            return;
        }
        format(cur_call, sizeof cur_call, "%s", call);
        cur_tg = tg;
        started = 1;
    }
    sbx_nxdn_want(want ? 1 : 0);
}

int nxdnnet_step(uint32_t now, int net_ok, uint8_t *out, int cap)
{
    return started ? sbx_nxdn_step(now, net_ok, out, cap) : 0;
}

int nxdnnet_in(uint32_t now, const uint8_t *p, int n, struct sbx_hsn_event *ev)
{
    if (ev)
        memset(ev, 0, sizeof *ev);
    return started ? sbx_nxdn_on_packet(now, p, n, ev) : SBX_HSN_JUNK;
}

int nxdnnet_close(uint8_t *out, int cap)
{
    if (!started)
        return 0;
    sbx_nxdn_want(0);
    return sbx_nxdn_step(0, 1, out, cap);
}

int nxdnnet_state(void)
{
    if (!started)
        return NXDNN_OFF;
    switch (sbx_nxdn_state()) {
    case SBX_HSN_OFF:     return NXDNN_OFF;
    case SBX_HSN_UP:      return NXDNN_LINKED;
    case SBX_HSN_WAITING:
    case SBX_HSN_GAVEUP:  return NXDNN_WAITING;
    default:              return NXDNN_LINKING;
    }
}

const char *nxdnnet_why_text(void)
{
    return started ? why_text(sbx_nxdn_why()) : "";
}

uint32_t nxdnnet_polls(void)
{
    struct sbx_hsn_counters c;

    if (!started)
        return 0;
    sbx_nxdn_counters(&c);
    return c.keepalives;
}

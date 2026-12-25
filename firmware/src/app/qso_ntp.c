/* Network time (SNTP) for the logbook's time rule: see qso_ntp.h.
 *
 * The policy here (off by default, a server only from the operator's file,
 * one ask an hour, no packet while off, a sanity check against GPS) is
 * host-tested with canned replies in test_qso_ntp.c. The real UDP exchange
 * on the Wi-Fi chip (qso_ntp_poll) needs a radio and is not tested here; it
 * builds and reads the datagram with crates/sntp through shackbox_sntp.h,
 * and holds nothing until a reply passes sbx_sntp_check. Receive only. */
#include "qso_ntp.h"
#include "shackbox_sntp.h"
#include "lib.h"

/* ---- the live state the logging path reads (qso_net_time) ---- */
static struct qso_ntp_state live;      /* off, no server, nothing held */

uint32_t qso_net_time(uint32_t now_ms)
{
    return qso_ntp_time(&live, now_ms);
}

/* ---- the pure policy and packet logic (driven by the test and the poll) ---- */

int qso_ntp_due(const struct qso_ntp_state *s, uint32_t now_ms)
{
    if (!s || !s->cfg.on || !s->cfg.server[0])
        return 0;                       /* off, or no server: never a built-in pool */
    if (!s->asked)
        return 1;
    return now_ms - s->sent_ms >= QSO_NTP_ASK_MS;
}

int qso_ntp_build(struct qso_ntp_state *s, uint32_t now_unix, uint32_t now_ms, uint8_t *out,
                  uint32_t cap)
{
    uint64_t tx;
    int n;

    if (!s || !s->cfg.on || !s->cfg.server[0])
        return -1;                      /* with SNTP off, or no server, no packet is built */
    tx = sbx_sntp_from_unix((int64_t)now_unix, 0);   /* 0 when the clock is unknown */
    n = sbx_sntp_request(out, cap, tx);
    if (n != SBX_SNTP_PACKET_LEN)
        return -1;
    s->sent_tx = tx;
    s->sent_ms = now_ms;
    s->asked = 1;
    return n;
}

int qso_ntp_reply(struct qso_ntp_state *s, const uint8_t *buf, uint32_t len, uint32_t now_ms,
                  int64_t gps_unix)
{
    struct sbx_sntp_reply reply;
    int64_t server_unix, skew;
    int r;

    if (!s)
        return SBX_SNTP_NULL;
    if (sbx_sntp_parse(buf, len, &reply) != 0)
        return SBX_SNTP_NULL;
    if ((r = sbx_sntp_check(&reply, s->sent_tx)) != SBX_SNTP_OK)
        return r;                       /* bogus, kiss of death, unsynced ...: nothing held */
    if (gps_unix) {                     /* a sanity bound when GPS is up */
        skew = sbx_sntp_gps_skew_s(&reply, gps_unix);
        if (skew < -86400 || skew > 86400)
            return SBX_SNTP_BOGUS;      /* more than a day off GPS: do not trust it */
    }
    server_unix = sbx_sntp_to_unix(reply.transmit);
    if (server_unix <= 0)
        return SBX_SNTP_BOGUS;
    s->have = 1;
    s->unix_s = (uint32_t)server_unix;
    s->at_ms = now_ms;
    return 0;
}

uint32_t qso_ntp_time(const struct qso_ntp_state *s, uint32_t now_ms)
{
    if (!s || !s->have || now_ms - s->at_ms >= QSO_NTP_FRESH_MS)
        return 0;
    return s->unix_s + (now_ms - s->at_ms) / 1000;   /* carried on by the tick */
}

/* ---- the Wi-Fi task's exchange (needs a radio; not host-tested) ----
 *
 * NOT YET WIRED TO A SOCKET. When the Wi-Fi task gains a UDP send/receive
 * for this, the body is: load live.cfg from the operator's file (off and
 * no server by default); when qso_ntp_due and Wi-Fi is joined, DNS the
 * server, qso_ntp_build a request, send it from a kept source port, and on
 * the reply call qso_ntp_reply with the GPS Unix time for the sanity check.
 * Until then qso_net_time returns 0 and the time rule falls through to the
 * held time (H) or the operator (M), exactly as if SNTP were off. */
void qso_ntp_poll(void)
{
    /* seam: no socket yet (see above); network features ship off anyway */
}

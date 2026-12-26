/* The network-time policy for the logbook's 'N' source (app/qso_ntp.c):
 * OFF by default, a server only from the operator's file, one ask an hour,
 * no packet built while OFF, a reply taken only when it checks out, and a
 * sanity bound against GPS. Driven with canned replies; no socket, no radio.
 * crates/sntp (shackbox_sntp.h) builds and reads the datagram. */
#include <stdio.h>
#include "rtos.h"
#include "shackbox_sntp.h"
#include "../app/qso_ntp.c"

/* a 64-bit NTP timestamp written big-endian, as on the wire */
static void put_be64(uint8_t *p, uint64_t v)
{
    for (int i = 7; i >= 0; i--) {
        p[i] = (uint8_t)v;
        v >>= 8;
    }
}

/* a server reply that echoes @originate and carries @server_unix */
static int make_reply(uint8_t *out, uint64_t originate, int64_t server_unix)
{
    memset(out, 0, SBX_SNTP_PACKET_LEN);
    out[0] = (0 << 6) | (4 << 3) | SBX_SNTP_MODE_SERVER;   /* LI 0, VN 4, mode 4 */
    out[1] = 1;                                            /* stratum 1 (primary) */
    out[2] = 4;                                            /* poll */
    out[3] = (uint8_t)(-20);                               /* precision */
    put_be64(out + 16, sbx_sntp_from_unix(server_unix, 0));/* reference */
    put_be64(out + 24, originate);                         /* originate: echoes the request */
    put_be64(out + 32, sbx_sntp_from_unix(server_unix, 0));/* receive */
    put_be64(out + 40, sbx_sntp_from_unix(server_unix, 0));/* transmit */
    return SBX_SNTP_PACKET_LEN;
}

int main(void)
{
    struct qso_ntp_state s;
    uint8_t pkt[SBX_SNTP_PACKET_LEN], rep[SBX_SNTP_PACKET_LEN];
    int64_t srv = 1793000000;      /* a made-up 2026 UTC, Unix seconds */

    /* default (off): never due, no packet built */
    memset(&s, 0, sizeof s);
    CHECK_EQ(qso_ntp_due(&s, 1000), 0);
    CHECK_EQ(qso_ntp_build(&s, (uint32_t)srv, 1000, pkt, sizeof pkt), -1);

    /* on but no server: still off (never a built-in pool) */
    s.cfg.on = 1;
    CHECK_EQ(qso_ntp_due(&s, 1000), 0);
    CHECK_EQ(qso_ntp_build(&s, (uint32_t)srv, 1000, pkt, sizeof pkt), -1);

    /* on + a server the operator set: due, builds a 48-byte request */
    strcpy(s.cfg.server, "ntp.example.invalid");
    CHECK_EQ(qso_ntp_due(&s, 1000), 1);
    CHECK_EQ(qso_ntp_build(&s, (uint32_t)srv, 1000, pkt, sizeof pkt), SBX_SNTP_PACKET_LEN);
    CHECK(s.asked && s.sent_ms == 1000 && s.sent_tx != 0);

    /* just asked: not due again until an hour has passed */
    CHECK_EQ(qso_ntp_due(&s, 1000 + 1000), 0);
    CHECK_EQ(qso_ntp_due(&s, 1000 + QSO_NTP_ASK_MS - 1), 0);
    CHECK_EQ(qso_ntp_due(&s, 1000 + QSO_NTP_ASK_MS), 1);

    /* a good reply (echoes the request, carries the server time): held */
    make_reply(rep, s.sent_tx, srv);
    CHECK_EQ(qso_ntp_reply(&s, rep, sizeof rep, 2000, 0), 0);
    CHECK(s.have && s.unix_s == (uint32_t)srv);
    CHECK_EQ(qso_ntp_time(&s, 2000), (uint32_t)srv);
    CHECK_EQ(qso_ntp_time(&s, 2000 + 90000), (uint32_t)srv + 90);   /* carried on by the tick */
    CHECK_EQ(qso_ntp_time(&s, 2000 + QSO_NTP_FRESH_MS), 0);         /* stale: no time */

    /* a reply that does not echo the request is refused, nothing held */
    {
        struct qso_ntp_state s2 = s;
        s2.have = 0;
        make_reply(rep, s2.sent_tx ^ 0x5555u, srv);
        CHECK(qso_ntp_reply(&s2, rep, sizeof rep, 3000, 0) != 0);
        CHECK(!s2.have);
    }
    /* a zero transmit time is refused */
    {
        struct qso_ntp_state s2 = s;
        s2.have = 0;
        make_reply(rep, s2.sent_tx, srv);
        memset(rep + 40, 0, 8);
        CHECK(qso_ntp_reply(&s2, rep, sizeof rep, 3000, 0) != 0);
        CHECK(!s2.have);
    }
    /* GPS sanity: a server more than a day off GPS is refused */
    {
        struct qso_ntp_state s2 = s;
        s2.have = 0;
        make_reply(rep, s2.sent_tx, srv);
        CHECK_EQ(qso_ntp_reply(&s2, rep, sizeof rep, 3000, srv - 200000), SBX_SNTP_BOGUS);
        CHECK(!s2.have);
        /* within a day: accepted */
        s2.have = 0;
        CHECK_EQ(qso_ntp_reply(&s2, rep, sizeof rep, 3000, srv - 10), 0);
        CHECK(s2.have);
    }

    /* the live state the logging path reads is off by default: no time */
    CHECK_EQ(qso_net_time(5000), 0);

    return check_done("test_qso_ntp");
}

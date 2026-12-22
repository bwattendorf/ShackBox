/* Host check of the SNTP C interface the way the ShackBox firmware would
 * call it: build a request and read it back, the delay/offset arithmetic
 * against a worked example, a reply's validity checks, a kiss-of-death
 * packet, the Unix/era conversion and the GPS sanity check. No sockets.
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <string.h>
#include "shackbox_sntp.h"

/* Exact quarter-second fractions (powers of two). */
#define Q0  0u
#define Q25 1073741824u
#define Q50 2147483648u
#define Q75 3221225472u

static uint64_t ts(uint32_t secs, uint32_t frac) { return ((uint64_t)secs << 32) | frac; }

int main(void)
{
    /* Request: first byte v4/client, transmit timestamp in the tail. */
    uint8_t req[SBX_SNTP_PACKET_LEN];
    uint64_t t1send = ts(0x12345678u, 0x9abcdef0u);
    if (sbx_sntp_request(req, sizeof req, t1send) != SBX_SNTP_PACKET_LEN) { printf("FAIL sntp: request\n"); return 1; }
    if (req[0] != 0x23) { printf("FAIL sntp: first byte %02x\n", req[0]); return 2; }
    struct sbx_sntp_reply r;
    if (sbx_sntp_parse(req, sizeof req, &r) != 0) return 3;
    if (r.mode != SBX_SNTP_MODE_CLIENT || r.version != 4 || r.transmit != t1send) return 4;

    uint8_t tiny[10] = {0};
    if (sbx_sntp_request(tiny, sizeof tiny, t1send) != -1) return 5;
    if (sbx_sntp_parse(req, 20, &r) != -1) return 6; /* short datagram refused */

    /* Worked example: T1=100.00 T2=150.25 T3=150.50 T4=100.75
     * delay = 0.50 s, offset = +50.00 s. */
    uint64_t t1 = ts(100, Q0), t2 = ts(150, Q25), t3 = ts(150, Q50), t4 = ts(100, Q75);
    if (sbx_sntp_delay_us(t1, t2, t3, t4) != 500000LL) { printf("FAIL sntp: delay\n"); return 7; }
    if (sbx_sntp_offset_us(t1, t2, t3, t4) != 50000000LL) { printf("FAIL sntp: offset\n"); return 8; }

    /* A server reply, assembled on the wire, that echoes our send. */
    uint8_t s[SBX_SNTP_PACKET_LEN];
    memset(s, 0, sizeof s);
    s[0] = (0 << 6) | (4 << 3) | SBX_SNTP_MODE_SERVER;
    s[1] = 2;    /* stratum */
    s[2] = 6;    /* poll */
    s[3] = (uint8_t)(-20); /* precision */
    s[4] = 0x00; s[5] = 0x01; s[6] = 0x00; s[7] = 0x00;   /* root delay 1.0 s */
    s[12] = 'G'; s[13] = 'P'; s[14] = 'S'; s[15] = 0;
    uint64_t sent = t1send;
    for (int i = 0; i < 8; i++) s[24 + i] = (uint8_t)(sent >> (56 - 8 * i));  /* originate */
    uint64_t srv_tx = ts(150, Q50);
    for (int i = 0; i < 8; i++) s[40 + i] = (uint8_t)(srv_tx >> (56 - 8 * i)); /* transmit */
    s[32] = s[24]; /* a nonzero receive timestamp */
    if (sbx_sntp_parse(s, sizeof s, &r) != 0) return 9;
    if (r.stratum != 2 || r.poll != 6 || r.precision != -20) return 10;
    if (r.ref_id[0] != 'G' || r.ref_id[1] != 'P' || r.ref_id[2] != 'S') return 11;
    if (sbx_sntp_check(&r, sent) != SBX_SNTP_OK) { printf("FAIL sntp: good reply refused\n"); return 12; }

    /* A reply that does not echo our transmit time is bogus. */
    if (sbx_sntp_check(&r, sent ^ 1) != SBX_SNTP_BOGUS) return 13;

    /* Kiss of death: stratum 0, code RATE. */
    s[1] = 0;
    s[12] = 'R'; s[13] = 'A'; s[14] = 'T'; s[15] = 'E';
    if (sbx_sntp_parse(s, sizeof s, &r) != 0) return 14;
    if (sbx_sntp_check(&r, sent) != SBX_SNTP_KOD) return 15;
    uint8_t code[4];
    if (sbx_sntp_kiss(&r, code) != SBX_SNTP_KISS_RATE) return 16;
    if (memcmp(code, "RATE", 4) != 0) return 17;

    /* Era conversion: era-1 start (seconds field 0, top bit clear) is
     * 2036-02-07 06:28:16 UTC = Unix 2085978496. A 2025 time round-trips. */
    if (sbx_sntp_to_unix(ts(0, 0)) != 2085978496LL) { printf("FAIL sntp: era1\n"); return 18; }
    int64_t now = 1766000000LL;
    uint64_t nts = sbx_sntp_from_unix(now, 0);
    if (sbx_sntp_to_unix(nts) != now) return 19;
    if (sbx_sntp_from_unix(2085978496LL, 0) >> 32 != 0) return 20; /* folds to field 0 */

    /* GPS sanity: server 2 s ahead of GPS. */
    memset(&r, 0, sizeof r);
    r.transmit = sbx_sntp_from_unix(now + 2, 0);
    if (sbx_sntp_gps_skew_s(&r, now) != 2) return 21;

    printf("PASS sntp: request/parse, delay 500ms offset 50s, checks, RATE KoD, 2036 era, GPS skew\n");
    return 0;
}

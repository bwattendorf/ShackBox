/* SNTP v4 client, packet side only, for ShackBox (shackbox-modes,
 * crates/sntp and crates/shackbox-ffi/src/sntp_if.rs). No sockets and no
 * network code: the firmware owns the UDP socket on the Wi-Fi chip and the
 * clock. These calls build the 48-byte request, read a reply into a struct,
 * run the RFC 4330 section 5 validity checks, decode kiss-of-death codes,
 * and do the round-trip delay, clock offset and Unix-time arithmetic
 * (correct through the 2036 era rollover).
 *
 * NTP timestamps are unsigned 64-bit, 32.32 fixed point: seconds since
 * 1900 in the high half, a 2^-32-second fraction in the low half. Pass the
 * client's current time as such a timestamp (sbx_sntp_from_unix builds one
 * from a Unix time). Integers only; one call does not keep state.
 * Sources: RFC 4330 and RFC 5905, read and cited; no program's source. */
#ifndef SHACKBOX_SNTP_H
#define SHACKBOX_SNTP_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_SNTP_PACKET_LEN 48

/* Leap indicator values. */
#define SBX_SNTP_LEAP_NONE   0
#define SBX_SNTP_LEAP_ADD    1
#define SBX_SNTP_LEAP_SUB    2
#define SBX_SNTP_LEAP_UNSYNC 3

/* Modes (the ones a client meets). */
#define SBX_SNTP_MODE_CLIENT 3
#define SBX_SNTP_MODE_SERVER 4

/* sbx_sntp_check return codes. */
#define SBX_SNTP_OK            0
#define SBX_SNTP_BAD_MODE     (-1)
#define SBX_SNTP_BAD_VERSION  (-2)
#define SBX_SNTP_BOGUS        (-3)  /* originate did not echo the request */
#define SBX_SNTP_ZERO_TX      (-4)
#define SBX_SNTP_KOD          (-5)  /* kiss of death; see sbx_sntp_kiss */
#define SBX_SNTP_UNSYNC       (-6)
#define SBX_SNTP_RESERVED     (-7)  /* reserved stratum 17..255 */
#define SBX_SNTP_NULL         (-8)

/* sbx_sntp_kiss kinds (and -1 = not a kiss-of-death packet). */
#define SBX_SNTP_KISS_OTHER 0
#define SBX_SNTP_KISS_DENY  1  /* stop querying this server */
#define SBX_SNTP_KISS_RSTR  2  /* stop querying this server */
#define SBX_SNTP_KISS_RATE  3  /* slow down, do not stop */

struct sbx_sntp_reply {
    int32_t leap;              /* SBX_SNTP_LEAP_* */
    int32_t version;
    int32_t mode;              /* SBX_SNTP_MODE_* */
    int32_t stratum;           /* 0 kiss-of-death, 1 primary, 2..15 secondary, 16 unsync */
    int32_t poll;              /* log2 seconds */
    int32_t precision;         /* log2 seconds */
    uint32_t root_delay;       /* raw 16.16 seconds */
    uint32_t root_dispersion;  /* raw 16.16 seconds */
    uint8_t ref_id[4];         /* kiss code / source name / address */
    uint64_t reference;        /* NTP 64-bit timestamps */
    uint64_t originate;        /* the request's transmit time, echoed */
    uint64_t receive;
    uint64_t transmit;
};

/* Build a 48-byte client request into out[0..len), setting the transmit
 * timestamp. Returns bytes written (48), or -1 (null/too short). */
int sbx_sntp_request(uint8_t *out, uint32_t len, uint64_t transmit);

/* Parse a datagram into *out. 0, or -1 (null, or shorter than 48). */
int sbx_sntp_parse(const uint8_t *buf, uint32_t len, struct sbx_sntp_reply *out);

/* Round-trip delay and clock offset, microseconds, from the four NTP
 * timestamps: t1 client send, t2 server receive, t3 server transmit,
 * t4 client receive. Offset is positive when the client is behind. */
int64_t sbx_sntp_delay_us(uint64_t t1, uint64_t t2, uint64_t t3, uint64_t t4);
int64_t sbx_sntp_offset_us(uint64_t t1, uint64_t t2, uint64_t t3, uint64_t t4);

/* NTP timestamp <-> Unix seconds (era-aware, correct through 2036). */
int64_t sbx_sntp_to_unix(uint64_t ntp);
uint64_t sbx_sntp_from_unix(int64_t unix_secs, uint32_t frac);

/* Whether a reply may be used, given the request's transmit timestamp.
 * SBX_SNTP_OK or a negative code above. */
int sbx_sntp_check(const struct sbx_sntp_reply *reply, uint64_t sent_transmit);

/* Kiss-of-death kind (SBX_SNTP_KISS_*), or -1 if not a kiss-of-death
 * packet; when code4 is not null, writes the four code bytes to it. */
int sbx_sntp_kiss(const struct sbx_sntp_reply *reply, uint8_t *code4);

/* Server transmit time minus a GPS Unix time, seconds (sanity check). */
int64_t sbx_sntp_gps_skew_s(const struct sbx_sntp_reply *reply, int64_t gps_unix);

#ifdef __cplusplus
}
#endif

#endif

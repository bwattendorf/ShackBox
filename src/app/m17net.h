/* The M17 reflector protocol, client side (m17net.c): the link to a
 * reflector's module, its keep-alive and the voice stream packets both
 * ways. No OS, no network: the hotspot (hotspot.c) sends what m17l_step()
 * gives and hands every datagram to m17n_parse().
 *
 * From published descriptions only (docs/PROVENANCE.md):
 *   [V] Vexillum M17 reference, https://vexdv.io/reference/m17/ (KC1AWV
 *       et al., read 2026-12-18): UDP, port 17000; CONN 11 bytes (tag,
 *       base-40 callsign 6, module letter 1), LSTN the same (listen only);
 *       ACKN and NACK 4 bytes, bare; PING, PONG, DISC 10 bytes (tag,
 *       callsign 6); the reflector PINGs each client every 5 s and drops
 *       one after 60 s without a packet; the stream packet 54 bytes: "M17 ",
 *       stream ID u16, the LICH 28 bytes (the LSF without its CRC:
 *       destination 6, source 6, TYPE 2, META 14), frame number u16 (0x8000
 *       the stream's last), 16 bytes of payload (Codec 2), CRC-16 (poly
 *       0x5935, initial 0xFFFF, MSB first) over bytes 0..51; one stream ID
 *       per transmission; all integers big endian. Its base-40 examples:
 *       N0CALL -> 00 00 4B 13 D1 06, W2FBI -> 00 00 01 61 AE 1F (the first
 *       character the least significant digit, as the M17 specification's
 *       address encoding, which modes/m17_core.c already follows).
 * The LSF's fields and the Codec 2 3200 payload (two 8-byte frames of
 * 20 ms) are the over-the-air ones (modes/m17_core.h). */
#ifndef M17NET_H
#define M17NET_H

#include <stdint.h>

#define M17N_PORT       17000
#define M17N_CONN_LEN   11
#define M17N_CALL_LEN   10              /* PING, PONG, DISC */
#define M17N_STREAM_LEN 54
#define M17N_LICH_LEN   28
#define M17N_PAYLOAD    16
#define M17N_LAST       0x8000u
#define M17N_OUT_MAX    M17N_STREAM_LEN

/* @call (up to 9 characters: A-Z 0-9 - / . and space; lower case taken
 * as upper) as 6 bytes of base 40: 0; -1 if empty, too long or holding
 * another character */
int m17n_call6(const char *call, uint8_t out[6]);

int m17n_conn(uint8_t out[M17N_CONN_LEN], const uint8_t call6[6], char module);
int m17n_pong(uint8_t out[M17N_CALL_LEN], const uint8_t call6[6]);
int m17n_disc(uint8_t out[M17N_CALL_LEN], const uint8_t call6[6]);

struct m17n_stream {
    uint16_t id;
    const uint8_t *lich;                /* 28 bytes: dst 6, src 6, TYPE 2, META 14 */
    uint16_t fn;                        /* without the last bit */
    uint8_t last;
    const uint8_t *payload;             /* 16 bytes */
};
/* the stream packet, its CRC made */
int m17n_stream(uint8_t out[M17N_STREAM_LEN], uint16_t id, const uint8_t lich[M17N_LICH_LEN], uint16_t fn, int last,
                const uint8_t payload[M17N_PAYLOAD]);

enum m17n_kind {
    M17N_JUNK,
    M17N_ACKN,
    M17N_NACK,
    M17N_PING,          /* the reflector's: answer with a PONG */
    M17N_PONG,
    M17N_DISC,          /* the reflector dropped us */
    M17N_STREAM,        /* *s filled; its CRC was good */
};
enum m17n_kind m17n_parse(const uint8_t *p, int n, struct m17n_stream *s);

/* ------------------------------------------------------------ the link */

#define M17L_ANSWER_MS   2000
#define M17L_TRIES       3
#define M17L_SILENT_MS   30000          /* the reflector PINGs every 5 s ([V]): six missed */
#define M17L_BACKOFF_MS  5000
#define M17L_BACKOFF_MAX 60000

enum m17l_state { M17L_OFF, M17L_NO_NET, M17L_LINKING, M17L_LINKED, M17L_WAITING };

struct m17l {
    enum m17l_state state;
    uint8_t call6[6];
    char mod;
    int want;
    uint8_t want_call6[6];
    char want_mod;
    int relink;                         /* a change while linked: DISC first */
    int pong_due;                       /* a PING to answer */
    uint32_t sent_at, heard_at, retry_at, backoff;
    int tries;
    const char *why;
    uint32_t links, pongs, losses, nacks;
};

void m17l_init(struct m17l *l);
/* LINK on (1) with @call to @mod ('A'..'Z'), or off */
void m17l_want(struct m17l *l, int want, const char *call, char mod);
/* the time passing: a packet to send into @out (M17N_OUT_MAX), its
 * length, else 0; call until 0 */
int m17l_step(struct m17l *l, uint32_t now, int net, uint8_t *out);
void m17l_heard(struct m17l *l, uint32_t now, enum m17n_kind k);
/* switching off: DISC into @out (its length) if linked or linking, else 0 */
int m17l_disc_now(struct m17l *l, uint8_t out[M17N_CALL_LEN]);

#endif

/* The YSF reflector protocol, client side (ysfnet.c): the link to a
 * reflector (a "room"), its keep-alive and the YSFD voice packets both
 * ways. No OS, no network.
 *
 * From published descriptions only (docs/PROVENANCE.md):
 *   [V] Vexillum YSF reference, https://vexdv.io/reference/ysf/ (KC1AWV et
 *       al., read 2026-12-18): UDP, port 42000, no authentication; YSFP
 *       (poll) 14 bytes: tag, callsign 10 space padded; the reflector
 *       answers with a YSFP whose callsign field holds its room's name;
 *       YSFU (unlink) 14 bytes, the same; YSFD (data) 5..200 bytes: the tag
 *       and a payload the reflector forwards as it is; a stream ends with a
 *       YSFD of 35 bytes or more whose byte 34 has bit 0 set, or 3 s with
 *       nothing; a session is dropped after 120 s without traffic.
 *   [Y] Yaesu, "Amateur Radio Digital Standards" rev 1.02 (modes/ysf
 *       facts.md): a frame on the air is 100 ms, 480 dibits: sync 20, FICH
 *       100, payload 360; 960 bits, 120 bytes.
 * OUR READING, NOT IN ANY DOCUMENT FOUND (check on a live reflector
 * before trusting it; docs/HOTSPOT.md): YSFD's payload as three 10-byte
 * callsign fields (gateway, source, destination: 4 + 30 bytes puts the
 * end flag at byte 34, where [V] reads it), then byte 34 (bit 0 the end;
 * a frame counter in bits 7..1), then one whole frame as on the air, 120
 * bytes, its dibits four to a byte, the first sent in the top two bits:
 * 155 bytes, within [V]'s 200. No GPL source was read for this. */
#ifndef YSFNET_H
#define YSFNET_H

#include <stdint.h>

#define YSFN_PORT      42000
#define YSFN_POLL_LEN  14
#define YSFN_CALL      10
#define YSFN_FRAME     120              /* bytes: 480 dibits */
#define YSFN_DATA_LEN  155
#define YSFN_DIBITS    480
#define YSFN_OUT_MAX   YSFN_DATA_LEN

/* @call as YSF's 10 characters, space padded, upper case: 0; -1 if empty
 * or longer than 10 */
int ysfn_call10(const char *call, char out[YSFN_CALL + 1]);

int ysfn_poll(uint8_t out[YSFN_POLL_LEN], const char call10[YSFN_CALL]);
int ysfn_unlink(uint8_t out[YSFN_POLL_LEN], const char call10[YSFN_CALL]);

/* a frame's 480 dibits (0..3) as 120 bytes and back */
void ysfn_pack(const uint8_t dib[YSFN_DIBITS], uint8_t out[YSFN_FRAME]);
void ysfn_unpack(const uint8_t in[YSFN_FRAME], uint8_t dib[YSFN_DIBITS]);

struct ysfn_data {
    char gw[YSFN_CALL + 1], src[YSFN_CALL + 1], dst[YSFN_CALL + 1];    /* trailing spaces cut */
    uint8_t counter;                    /* 0..127 */
    uint8_t end;
    const uint8_t *frame;               /* 120 bytes */
};
/* YSFD from its fields (callsigns space padded to 10, cut past 10) */
int ysfn_data(uint8_t out[YSFN_DATA_LEN], const char *gw, const char *src, const char *dst, uint8_t counter, int end,
              const uint8_t frame[YSFN_FRAME]);

enum ysfn_kind {
    YSFN_JUNK,
    YSFN_POLL,          /* the reflector's answer: *room its name (10, cut) */
    YSFN_DATA,          /* *d filled (the full 155 bytes) */
    YSFN_END,           /* a short YSFD with the end bit ([V]): the stream's end, no frame */
};
enum ysfn_kind ysfn_parse(const uint8_t *p, int n, char room[YSFN_CALL + 1], struct ysfn_data *d);

/* ------------------------------------------------------------ the link */

#define YSFL_ANSWER_MS   2000
#define YSFL_TRIES       3
#define YSFL_POLL_MS     10000          /* our poll while linked: well under [V]'s 120 s */
#define YSFL_SILENT_MS   60000
#define YSFL_BACKOFF_MS  5000
#define YSFL_BACKOFF_MAX 60000

enum ysfl_state { YSFL_OFF, YSFL_NO_NET, YSFL_LINKING, YSFL_LINKED, YSFL_WAITING };

struct ysfl {
    enum ysfl_state state;
    char call10[YSFN_CALL + 1];
    char room[YSFN_CALL + 1];           /* as the reflector named itself; "" once it is
                                           not linked (a dropped link, no network, another
                                           host: the old name stayed, seen 2026-12-23) */
    int want, relink;
    char want_call[YSFN_CALL + 1];
    uint32_t sent_at, heard_at, retry_at, backoff;
    int tries;
    const char *why;
    uint32_t links, polls, losses;
};

void ysfl_init(struct ysfl *l);
void ysfl_want(struct ysfl *l, int want, const char *call);
int ysfl_step(struct ysfl *l, uint32_t now, int net, uint8_t *out);
/* a packet from the reflector (@room its YSFP's) */
void ysfl_heard(struct ysfl *l, uint32_t now, enum ysfn_kind k, const char *room);
int ysfl_unlink_now(struct ysfl *l, uint8_t out[YSFN_POLL_LEN]);

#endif

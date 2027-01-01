/* The DMR Homebrew Repeater Protocol, client side (hbp.c): the login to a
 * DMR master (BrandMeister, TGIF, FreeDMR and the like), its keep-alive,
 * options (static talk groups) and the DMRD voice packets both ways. No
 * OS, no network: the hotspot (hotspot.c) sends what hbl_step() gives and
 * hands every datagram to hbp_parse().
 *
 * From published descriptions only (no GPL code was read; docs/PROVENANCE.md):
 *   [H] "DMRplus IPSC Protocol for HB repeater" (DL5DI, G4KLX, DG1HT,
 *       2015-07-26), as tabulated in OK-DMR's DMR-HAM-Protocols
 *       homebrew-2015.md (read 2026-12-18): RPTL 8 bytes (tag, repeater ID
 *       u32 big endian); the master's ACK carries a 4-byte challenge;
 *       RPTK 40 bytes: tag, ID, SHA-256(challenge || password); RPTC 302
 *       bytes; ping and pong 11 bytes (tag 7, ID 4), a ping every 60 s
 *       recommended, the master's time-out 5 minutes; MSTNAK means log in
 *       again; MSTCL 9 bytes, the master closing; RPTCL 9 bytes; DMRD: tag
 *       4, sequence 1, source u24, destination u24, repeater ID u32, flags
 *       1, stream ID u32 (one per PTT press), 33 bytes of the burst as on
 *       the air; flags: timeslot (1 bit, 1 = slot 2), call type (1 bit, 1
 *       = private), frame type (2 bits: 0 voice, 1 voice sync, 2 data
 *       sync), data type or voice sequence (4 bits, 0 = A).
 *   [V] Vexillum DMR reference, https://vexdv.io/reference/dmr/ (KC1AWV et
 *       al., read 2026-12-18), the MMDVM-style variant the networks use
 *       now: the tags RPTACK (10 bytes: the challenge after RPTL, the ID
 *       after RPTK and RPTC), MSTNAK (6 bytes), RPTPING / MSTPONG; RPTC's
 *       layout (ID at 4, callsign 8 at 8, RX and TX frequency 9 ASCII
 *       digits each, power 2, colour code 2, latitude 8, longitude 9,
 *       height 3, location 20, description 19, slots 1 ('4' simplex), URL
 *       124, software ID 40, package ID 40); RPTO (tag, ID, free text
 *       options); DMRD 55 bytes; the flags' bit order (0x80 slot 2, 0x40
 *       private, 0x30 frame type, 0x0F data type / voice sequence); a
 *       master's session time-out 120 s.
 * Where they differ, both are taken in (MSTACK or RPTACK, a 6- or 10-byte
 * MSTNAK, MSTPONG or RPTPONG); what is sent is [V]'s.
 *
 * The password: kept in struct hbl only for the challenge's answer, never
 * in a log line, a status copy or the console; hbl_init and
 * hbl_want("") wipe it. */
#ifndef HBP_H
#define HBP_H

#include <stdint.h>

#define HBP_PORT        62031           /* [H], [V]: the master's usual port */
#define HBP_RPTL_LEN    8
#define HBP_RPTK_LEN    40
#define HBP_RPTC_LEN    302
#define HBP_PING_LEN    11
#define HBP_RPTCL_LEN   9
#define HBP_DMRD_LEN    55              /* 53 and BER, RSSI ([V]) */
#define HBP_DMRD_MIN    53              /* [H]: without them */
#define HBP_OPTS_MAX    100             /* RPTO's text, at most */
#define HBP_PASS_MAX    40
#define HBP_OUT_MAX     HBP_RPTC_LEN    /* the longest packet sent */

/* ------------------------------------------------------------ packets */

int hbp_rptl(uint8_t out[HBP_RPTL_LEN], uint32_t id);
/* the challenge's answer: SHA-256 of the 4 challenge bytes then the password */
int hbp_rptk(uint8_t out[HBP_RPTK_LEN], uint32_t id, const uint8_t challenge[4], const char *pass);
int hbp_ping(uint8_t out[HBP_PING_LEN], uint32_t id);
int hbp_rptcl(uint8_t out[HBP_RPTCL_LEN], uint32_t id);
/* RPTO: the options text (BrandMeister's "TS2=91;..." and the like, as
 * typed: the network says what it takes); its length, or -1 if too long
 * or holding a control character */
int hbp_rpto(uint8_t *out, int size, uint32_t id, const char *opts);

/* RPTC: what the master is told about the hotspot */
struct hbp_config {
    char call[9];                       /* up to 8 */
    uint32_t rx_hz, tx_hz;              /* 0 .. 999999999 */
    uint8_t power_dbm;                  /* 0 .. 99 */
    uint8_t cc;                         /* 1 .. 15 */
    int32_t lat_e6, lon_e6;             /* 0, 0: none sent */
    uint16_t height_m;                  /* 0 .. 999 */
    const char *location, *description, *url;    /* "" or NULL: blank */
};
int hbp_rptc(uint8_t out[HBP_RPTC_LEN], uint32_t id, const struct hbp_config *c);

/* DMRD */
enum { HBP_FT_VOICE = 0, HBP_FT_VOICE_SYNC = 1, HBP_FT_DATA_SYNC = 2 };
struct hbp_dmrd {
    uint8_t seq;                        /* the packet counter */
    uint32_t src, dst;                  /* 24 bits each */
    uint32_t rptr;                      /* the repeater (hotspot) ID */
    uint8_t slot;                       /* 1 or 2 */
    uint8_t priv;                       /* 1: private call, 0: group */
    uint8_t frame_type;                 /* HBP_FT_* */
    uint8_t dtype;                      /* data type (data sync) or voice sequence 0..5 (A..F) */
    uint32_t stream;
    const uint8_t *burst;               /* 33 bytes (parse: in the datagram) */
};
/* the packet (HBP_DMRD_LEN, BER and RSSI 0) from @d and its burst */
int hbp_dmrd(uint8_t out[HBP_DMRD_LEN], const struct hbp_dmrd *d);

enum hbp_kind {
    HBP_JUNK,
    HBP_ACK,            /* RPTACK / MSTACK: *value the 4 bytes after the tag (challenge or ID) */
    HBP_NAK,            /* MSTNAK */
    HBP_PONG,           /* MSTPONG / RPTPONG with our ID */
    HBP_CLOSE,          /* MSTCL with our ID: the master closed us */
    HBP_DMRD,           /* *d filled */
};
/* a datagram of @n bytes from the master. @id our repeater ID. MSTACK's
 * 14-byte form ([H]: ID then challenge) gives the challenge in *value. */
enum hbp_kind hbp_parse(const uint8_t *p, int n, uint32_t id, uint32_t *value, struct hbp_dmrd *d);

/* ------------------------------------------------------------ the link */

#define HBL_ANSWER_MS   3000            /* each login step's answer waited for */
#define HBL_TRIES       3               /* RPTL tries before backing off */
#define HBL_PING_MS     10000           /* our ping while linked (under [H]'s 60 s and [V]'s 120 s) */
#define HBL_SILENT_MS   60000           /* nothing from the master that long: lost */
#define HBL_BACKOFF_MS  5000            /* the first wait after a failure; doubles */
#define HBL_BACKOFF_MAX 120000
#define HBL_NAK_MS      60000           /* after a refusal: [H] says not at once */

enum hbl_state {
    HBL_OFF,            /* not wanted */
    HBL_NO_NET,         /* wanted; no socket yet */
    HBL_LOGIN,          /* RPTL sent: waiting for the challenge */
    HBL_AUTH,           /* RPTK sent */
    HBL_CONFIG,         /* RPTC sent */
    HBL_OPTIONS,        /* RPTO sent */
    HBL_LINKED,
    HBL_WAITING,        /* failed: again at retry_at */
};

struct hbl {
    enum hbl_state state;
    uint32_t id;                        /* the hotspot's repeater ID */
    char pass[HBP_PASS_MAX + 1];
    char opts[HBP_OPTS_MAX + 1];
    struct hbp_config cfg;
    uint8_t challenge[4];
    uint32_t sent_at, heard_at, retry_at, backoff;
    int tries;
    int want;
    int relog;                          /* a setting changed while logged in: close, log in again */
    uint8_t pend[HBP_OUT_MAX];          /* an answer to the master's last packet, sent at the next step */
    int pend_n;
    const char *why;                    /* the last failure, for the page (never the password) */
    uint32_t logins, pings, losses, naks;
};

void hbl_init(struct hbl *l);
/* wanted (1) with these, or not (0); a change of ID, password or options
 * while linked logs in again. @cfg copied. */
void hbl_want(struct hbl *l, int want, uint32_t id, const char *pass, const char *opts,
              const struct hbp_config *cfg);
/* the time passing; @net 1 while the socket can reach the master. A
 * packet to send into @out (HBP_OUT_MAX): its length, else 0. Call until 0
 * (also at once after hbl_heard: the login's next packet comes from here). */
int hbl_step(struct hbl *l, uint32_t now, int net, uint8_t *out);
/* a packet from the master as hbp_parse() saw it (@value its) */
void hbl_heard(struct hbl *l, uint32_t now, enum hbp_kind k, uint32_t value);
/* switching off: RPTCL into @out (its length) if logged in or logging in,
 * else 0; off either way */
int hbl_close_now(struct hbl *l, uint8_t out[HBP_RPTCL_LEN]);
const char *hbl_state_name(int state);
/* why a login failed, by the step the master refused (the page has them in
 * its own language: compare the pointer). A refusal carries no reason of
 * its own: they say what was asked then, and what to look at */
extern const char hbl_why_id[], hbl_why_pass[], hbl_why_config[], hbl_why_silent[];

#endif

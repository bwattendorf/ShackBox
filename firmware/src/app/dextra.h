/* DExtra, receive only (dextra.c): the packets a gateway sends to link to
 * an XRF reflector's module and keep that link, the reflector's answers,
 * and the link's state. No OS, no network: the hotspot (hotspot.c) sends
 * what dxl_step() gives and hands every datagram to dextra_parse().
 *
 * What the link sends: the link request, the unlink request, the
 * keep-alive. Voice goes to the reflector only through the relay's
 * packets below (dsvt_*), which only the hotspot's RELAY uses.
 *
 * The packets, from published descriptions only (no GPL code was read):
 *   [V] Vexillum DExtra reference, https://vexdv.io/reference/dextra/
 *       (KC1AWV et al., read 2026-12-15): UDP port 30001; the link request
 *       11 bytes: our callsign 8 (space padded), our module at byte 8, the
 *       reflector's module at byte 9, a revision byte at byte 10 (values
 *       other than the two it names give "revision 0"); the reply for
 *       revision 0: the request's first 10 bytes then "ACK" and a 0, 14
 *       bytes; unlink: the same 11 bytes with a space as the reflector's
 *       module; keep-alive: 9 bytes, a callsign 8 then one reserved byte,
 *       sent by the reflector to each linked client, which "should reply to
 *       each received keepalive with one of its own (or otherwise poll
 *       periodically)"; the reflector drops a client after 30 s without a
 *       packet from it. No refusal packet is described there: a 14-byte
 *       echo of our request without "ACK" is taken as a refusal here (our
 *       reading, not the reference's).
 *   [K] Kristoff Bonne ON1ARF, "Format of files and UDP-streams used on
 *       D-STAR" (2011), https://www.qsl.net/kb9mwr/projects/dv/dstar/
 *       formats%20of%20files%20and%20UDP-streams%20used%20on%20D-STAR.pdf:
 *       the DSVT voice stream: a 56-byte header packet ("DSVT", 0x10 at
 *       byte 4, the 16-bit stream ID at 12..13, the radio header's 41
 *       bytes at 15..55: flags 3, destination (RPT2) 8, departure (RPT1) 8,
 *       companion (UR) 8, own 1 (MY) 8, own 2 4, checksum 2), then 27-byte
 *       voice packets ("DSVT", 0x20 at byte 4, the stream ID, the frame
 *       counter 0..20 at byte 14, plus 0x40 in the last frame; AMBE 9 bytes
 *       at 15..23; slow data 3 bytes at 24..26). [V] gives the same sizes
 *       and offsets.
 *   W6KD, "Reflections on Reflectors" 1.02 (2016): XRF names are "XRF" and
 *       three digits, modules single letters; DExtra's port 30001 must be
 *       reachable from outside (the reflector sends to it).
 * Timing chosen here (no description fixes the client's): a keep-alive
 * every DXL_POLL_MS; the link taken as lost after DXL_SILENT_MS with
 * nothing from the reflector (it keeps sending its keep-alives, [V]).
 *
 * The keep-alive's reserved byte is sent as 0; the revision byte as 0
 * (revision 0, the 14-byte "ACK" reply, [V]). */
#ifndef DEXTRA_H
#define DEXTRA_H

#include <stdint.h>

#define DEXTRA_PORT      30001
#define DEXTRA_CALL_LEN  8
#define DEXTRA_LINK_LEN  11
#define DEXTRA_REPLY_LEN 14
#define DEXTRA_POLL_LEN  9
#define DSVT_HEADER_LEN  56
#define DSVT_VOICE_LEN   27
#define DSVT_HDR_AT      15             /* the radio header's 41 bytes in the header packet */
#define DSVT_LAST        0x40           /* in the frame counter: the stream's last frame */
#define DEXTRA_LOCAL_MOD 'B'            /* our module letter in the link request */

#define DEXTRA_REF_LEN   6              /* "XRF012" */
#define DEXTRA_HOST_MAX  39

/* @call (a saved My Call, upper case) as DExtra's 8 characters, space
 * padded, into @out (9 bytes, ended): 0; -1 if empty, longer than 8 or
 * with a '/' (D-STAR's callsign field holds 8, no suffix) */
int dextra_call8(const char *call, char out[DEXTRA_CALL_LEN + 1]);

/* a reflector's name: "XRF" and three digits (case ignored) into @out (7
 * bytes, capitals): 0, or -1 (and "") */
int dextra_ref(const char *in, char out[DEXTRA_REF_LEN + 1]);

/* a D-STAR reflector name reachable with the DExtra protocol: "XRF" and
 * three digits, or "XLX" and three letters/digits (XLX reflectors run the
 * DExtra protocol), case ignored, into @out (7 bytes, capitals): 0 and (if
 * @is_xlx) *is_xlx set to 1 for an XLX name, 0 for XRF; -1 (and "") for
 * anything else (REF/DPlus and DCS are refused: no open link). */
int dextra_dstar_ref(const char *in, char out[DEXTRA_REF_LEN + 1], int *is_xlx);

/* the reflector's host name as the XRF reflectors' DNS names go:
 * "XRF012" -> "xrf012.xreflector.net"; @out at least DEXTRA_HOST_MAX + 1 */
void dextra_ref_host(const char *ref, char *out, int size);

/* a host as typed: letters, digits, '.', '-', 1..DEXTRA_HOST_MAX long,
 * not starting or ending with '.' or '-': 1, else 0 */
int dextra_host_ok(const char *host);

/* a dotted IPv4 address ("192.0.2.1") into *ip (host order): 1; else 0 */
int dextra_ipv4(const char *s, uint32_t *ip);

/* the link request (@ref_mod 'A'..'Z') or, with @ref_mod ' ', the unlink:
 * DEXTRA_LINK_LEN bytes into @out */
int dextra_link_packet(uint8_t out[DEXTRA_LINK_LEN], const char call8[DEXTRA_CALL_LEN], char ref_mod);
/* the keep-alive: DEXTRA_POLL_LEN bytes into @out */
int dextra_poll_packet(uint8_t out[DEXTRA_POLL_LEN], const char call8[DEXTRA_CALL_LEN]);

enum dextra_kind {
    DX_JUNK,            /* nothing we know: dropped */
    DX_POLL,            /* the reflector's keep-alive */
    DX_ACK,             /* our link request accepted */
    DX_REFUSED,         /* our link request echoed without ACK */
    DX_UNLINKED,        /* the answer to an unlink */
    DX_HEADER,          /* a DSVT voice header */
    DX_VOICE,           /* a DSVT voice frame */
};

struct dsvt {
    uint16_t id;                        /* the stream ID, as the two bytes come (low first) */
    uint8_t seq;                        /* the frame counter, 0..20 (DX_VOICE) */
    uint8_t last;                       /* 1: the stream's last frame */
    const uint8_t *hdr;                 /* DX_HEADER: the radio header's 41 bytes */
    const uint8_t *ambe;                /* DX_VOICE: 9 bytes */
    const uint8_t *slow;                /* DX_VOICE: 3 bytes, as sent (scrambled) */
};

/* a datagram of @n bytes: what it is; *v filled for DX_HEADER, DX_VOICE.
 * @call8 and @ref_mod: our request, for the reply's echo. Every length
 * and field is checked: anything else is DX_JUNK. */
enum dextra_kind dextra_parse(const uint8_t *p, int n, const char call8[DEXTRA_CALL_LEN], char ref_mod,
                              struct dsvt *v);

/* ------------------------------------------------------------ voice sent
 * The hotspot's RELAY (hs_core.h): a D-STAR call the radio hears on RF,
 * passed to the linked reflector. Only the hotspot task sends these, and
 * only with the hotspot and RELAY on (hotspot.c); the link alone never
 * does. The layout, every byte, from [K] (ON1ARF's document, read again
 * 2026-12-18 in full): the header packet "DSVT", 0x10, 00 00 00, 0x20,
 * 00 01 01, the stream ID (2 bytes: low first, as dextra_parse reads it,
 * [V]), 0x80, the radio header's 41 bytes; a voice packet "DSVT", 0x20,
 * 00 00 00, 0x20, 00 01 01, the stream ID, the frame counter 0..20 (plus
 * 0x40 in the stream's last), AMBE 9, slow data 3. */
int dsvt_header_packet(uint8_t out[DSVT_HEADER_LEN], uint16_t id, const uint8_t hdr41[41]);
int dsvt_voice_packet(uint8_t out[DSVT_VOICE_LEN], uint16_t id, int seq, int last, const uint8_t ambe9[9],
                      const uint8_t slow3[3]);
/* The radio header a relayed call goes to the reflector with
 * (modes/dstar_core.h dstar_header_make, its P_FCS made): RPT2 the
 * reflector and its module ("XRF012 C"), RPT1 our call with our module
 * DEXTRA_LOCAL_MOD (the gateway's own, as a hotspot names itself to the
 * reflector in its link request), UR "CQCQCQ", MY1 and MY2 the speaker's
 * as the handheld sent them. 0, or -1 (no reflector or call: nothing
 * made) */
int dextra_relay_header(uint8_t out41[41], const char *ref, char ref_mod, const char call8[DEXTRA_CALL_LEN],
                        const char *my1, const char *my2);


/* ------------------------------------------------------------ the link */

#define DXL_ANSWER_MS   2000            /* a link request's answer waited for */
#define DXL_TRIES       3               /* requests before backing off */
#define DXL_POLL_MS     5000            /* our keep-alive, while linked */
#define DXL_SILENT_MS   30000           /* nothing from the reflector that long: lost */
#define DXL_BACKOFF_MS  5000            /* the first wait before trying again; doubles */
#define DXL_BACKOFF_MAX 60000

enum dxl_state {
    DXL_OFF,            /* LINK off */
    DXL_NO_NET,         /* LINK on, no network (Wi-Fi off, no address, no reflector address) */
    DXL_LINKING,        /* requests sent, waiting for the ACK */
    DXL_LINKED,
    DXL_WAITING,        /* failed (no answer, refused, lost): again at retry_at */
};

struct dxl {
    enum dxl_state state;
    char call8[DEXTRA_CALL_LEN + 1];
    char mod;                           /* the reflector's module */
    uint32_t sent_at;                   /* the last request or keep-alive */
    uint32_t heard_at;                  /* the reflector's last packet */
    uint32_t retry_at;
    uint32_t backoff;
    int tries;
    int refused;                        /* the last failure was a refusal */
    const char *why;                    /* the last failure, for the page */
    int want;                           /* dxl_want()'s: LINK on, with these */
    char want_call[DEXTRA_CALL_LEN + 1];
    char want_mod;
    uint32_t links, polls, losses;      /* counters */
};

void dxl_init(struct dxl *l);
/* the request: @want (LINK on) with @call8 to module @mod; a change of
 * either while linked unlinks first (the next dxl_step) */
void dxl_want(struct dxl *l, int want, const char *call8, char mod);
/* the time passing: @net 1 while the socket can reach the reflector. A
 * packet to send into @out: its length, else 0. Call it until it gives 0. */
int dxl_step(struct dxl *l, uint32_t now, int net, uint8_t out[DEXTRA_LINK_LEN]);
/* a packet from the reflector, as dextra_parse() saw it */
void dxl_heard(struct dxl *l, uint32_t now, enum dextra_kind k);
/* switching off: the unlink into @out (its length) if a link was up or
 * being made, else 0; the link off either way (LINK stays as saved) */
int dxl_unlink_now(struct dxl *l, uint8_t out[DEXTRA_LINK_LEN]);

#endif

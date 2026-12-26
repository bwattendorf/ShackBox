/* The P25 and NXDN reflector-network links for ShackBox (shackbox-modes,
 * crates/hsnet and crates/shackbox-ffi/src/hsnet_if.rs).
 *
 * Two session state machines, one P25, one NXDN, each linking to one
 * reflector over Wi-Fi the way DMR/YSF/M17 do: the firmware owns the one
 * UDP socket and a millisecond clock, sends whatever sbx_<net>_step gives
 * and hands every datagram to sbx_<net>_on_packet. P25 is UDP 41000, NXDN
 * UDP 41400 (the firmware sets the port from the operator's SERVER/PORT).
 *
 * Framing and link state only: nothing here opens a socket, reads the
 * clock or keys the radio. The published descriptions the hsnet crate
 * cites (docs/PROVENANCE.md) give the login/keep-alive/unlink packets, a
 * relayed frame's caller id, talk group and stream-end, and P25's voice
 * records: each P25 frame's IMBE bits come out (sbx_hsn_event.voice), for
 * the firmware's vocoder. Where an NXDN frame's voice is has NOT been
 * published: none comes out until a capture shows it
 * (sbx_nxdn_voice_known). The links use no password: P25 and NXDN reflectors accept a client by its
 * callsign (NXDN also a talk group) alone.
 *
 * Integers and pointers only (no float by value); one task, never from an
 * interrupt. */
#ifndef SHACKBOX_HSNET_H
#define SHACKBOX_HSNET_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* sbx_<net>_on_packet kind, and sbx_hsn_event.kind */
#define SBX_HSN_JUNK   0        /* nothing we recognise */
#define SBX_HSN_ACCEPT 1        /* the reflector accepted our poll */
#define SBX_HSN_DATA   2        /* a relayed voice/data frame */

/* sbx_<net>_state, the same numbering hs_net.c's link state uses */
#define SBX_HSN_OFF     0       /* off / not wanted */
#define SBX_HSN_LINKING 1       /* connecting, retrying or waiting on the net */
#define SBX_HSN_UP      2       /* linked */
#define SBX_HSN_WAITING 3       /* a failure; backing off before retrying */
#define SBX_HSN_GAVEUP  4       /* gave up after too many failures */

/* sbx_<net>_why */
#define SBX_HSN_WHY_NONE      0
#define SBX_HSN_WHY_NO_ANSWER 1 /* the reflector never accepted the poll */
#define SBX_HSN_WHY_SILENT    2 /* accepted, then went silent */
#define SBX_HSN_WHY_REFUSED   3 /* refused the poll */

#define SBX_HSN_VOICE_N     4   /* most voice frames in a datagram */
#define SBX_HSN_VOICE_BYTES 11  /* bytes a voice frame takes here */

/* what sbx_<net>_on_packet read from one datagram */
struct sbx_hsn_event {
    int32_t kind;               /* SBX_HSN_JUNK / _ACCEPT / _DATA */
    uint32_t source;            /* talker id (NXDN id, or P25 unit id from an LDU1); 0 none */
    uint32_t dest;              /* talk group (P25: only in the one record that has it); 0 none */
    int32_t group;              /* 1 a group call (always 0 for P25) */
    int32_t end;                /* 1 this frame ends the stream */
    int32_t crypt;              /* encrypted: 1 yes, 0 no, -1 this frame does not say */
    int32_t slot;               /* P25: the voice record's place in the superframe, 0..17; -1 none */
    uint8_t voice_n;            /* voice frames below, 0..SBX_HSN_VOICE_N */
    uint8_t voice_bits;         /* bits in each: 88 IMBE, 49 AMBE+2 (both without FEC), 72 AMBE+2 with */
    uint8_t voice[SBX_HSN_VOICE_N][SBX_HSN_VOICE_BYTES];   /* the first bit on top of byte 0 */
};

/* where the voice is in an NXDN reflector's data frame (hsnet::nxdn::Layout) */
struct sbx_nxdn_layout {
    uint8_t frames;             /* voice frames in a datagram, 1..4 */
    uint8_t bits;               /* bits in each: 49 or 72 */
    uint8_t lsb_first;          /* 1: a byte's bottom bit first */
    uint8_t flag_at, flag_mask, flag_value; /* voice when (byte flag_at & flag_mask) == flag_value */
    uint16_t first_bit[SBX_HSN_VOICE_N];    /* each frame's first bit, from the datagram's start */
};

struct sbx_hsn_counters {
    uint32_t connects;          /* connects accepted */
    uint32_t keepalives;        /* keep-alive polls sent */
    uint32_t losses;            /* links lost or refused */
};

/* ----------------------------------------------------------------- P25 */
/* start (or restart) with our callsign; off until sbx_p25_want(1).
 * 0, or a negative code for a bad or null callsign (state left unchanged) */
int sbx_p25_start(const char *call);
void sbx_p25_want(int on);
/* a tick: the packet to send into @out (@cap bytes), its length, 0 none */
int sbx_p25_step(uint32_t now, int net, uint8_t *out, int cap);
/* a datagram in; fills @ev (if not null); returns the kind */
int sbx_p25_on_packet(uint32_t now, const uint8_t *p, int n, struct sbx_hsn_event *ev);
int sbx_p25_state(void);
int sbx_p25_why(void);
void sbx_p25_counters(struct sbx_hsn_counters *out);
/* 1: the datagrams sbx_p25_build makes are shown to be right on a real
 * reflector; 0 (now): not, so the firmware sends none */
int sbx_p25_send_proven(void);
/* a datagram to send into @out (@cap bytes), its length, 0 none: @slot
 * 0..17 the voice record of that place, its IMBE frame @voice (11 bytes);
 * -1 the start; else the stream's end */
int sbx_p25_build(int slot, const uint8_t *voice, uint32_t source, uint32_t tg, uint8_t *out, int cap);

/* ---------------------------------------------------------------- NXDN */
/* start (or restart) with our callsign and the talk group to poll with */
int sbx_nxdn_start(const char *call, uint16_t tg);
void sbx_nxdn_want(int on);
uint32_t sbx_nxdn_talkgroup(void);
int sbx_nxdn_step(uint32_t now, int net, uint8_t *out, int cap);
int sbx_nxdn_on_packet(uint32_t now, const uint8_t *p, int n, struct sbx_hsn_event *ev);
int sbx_nxdn_state(void);
int sbx_nxdn_why(void);
void sbx_nxdn_counters(struct sbx_hsn_counters *out);
/* 1: where the voice is in a data frame is known; 0 (now): no voice */
int sbx_nxdn_voice_known(void);
/* another layout (a capture's to try, the tests'); 0 the built-in one.
 * 0, or -1 one that can not be (the one in use stays) */
int sbx_nxdn_set_layout(const struct sbx_nxdn_layout *l);

#ifdef __cplusplus
}
#endif

#endif

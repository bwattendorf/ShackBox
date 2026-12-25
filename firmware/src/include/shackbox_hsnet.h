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
 * clock or keys the radio. The published P25/NXDN reflector descriptions
 * the hsnet crate cites (docs/PROVENANCE.md) give the login/keep-alive/
 * unlink packets and, from a relayed frame, the caller id, talk group and
 * stream-end; the frame body (the IMBE/AMBE codec words) is NOT described
 * there, so no voice is decoded and nothing is sent on the air. The links
 * use no password: P25 and NXDN reflectors accept a client by its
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

/* what sbx_<net>_on_packet read from one datagram */
struct sbx_hsn_event {
    int32_t kind;               /* SBX_HSN_JUNK / _ACCEPT / _DATA */
    uint32_t source;            /* talker id (NXDN id, or P25 unit id from an LDU1); 0 none */
    uint32_t dest;              /* NXDN talk group; 0 for P25 */
    int32_t group;              /* 1 a group call (always 0 for P25) */
    int32_t end;                /* 1 this frame ends the stream */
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

#ifdef __cplusplus
}
#endif

#endif

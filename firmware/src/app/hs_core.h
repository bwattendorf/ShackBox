/* The hotspot's core (hs_core.c): what a simplex hotspot decides, apart
 * from any radio, socket or task. No OS, no network; the hotspot task
 * (hotspot.c) and the host tests call it.
 *
 * The shape (docs/HOTSPOT.md): a handheld talks to the radio on one
 * simplex frequency (the RF side: the radio's own mode receivers and
 * transmitters, src/modes); the radio talks to one network over Wi-Fi (the
 * network side: hbp.h DMR Homebrew, ysfnet.h YSF, m17net.h M17,
 * dextra.h D-STAR). Between them, every call is a list of voice frames of
 * one codec with who sent it and where to; this core says where a call
 * goes (hs_route_rf, hs_route_net), who has the one channel (hs_floor:
 * the radio is half duplex, one receiver), and keeps the calls heard
 * (hs_heard).
 *
 * Cross-mode: a call keeps its voice frames when both sides use the same
 * codec (DMR, YSF V/D, NXDN: AMBE+2 frames, carried in each mode's 72-bit
 * form, call_rx.h's codec 1); only the framing around them changes
 * (HSR_REFRAME). Pairs with different codecs (D-STAR's AMBE, P25's IMBE,
 * M17's Codec 2) are decoded and encoded again on the ARM (HSR_TRANSCODE,
 * hs_xcode.h) when the operator turned XCODE on (cfg xcode); with it off
 * (the default) they are refused (HSW_CODEC). docs/HOTSPOT.md.
 *
 * Transmit: a network call goes on the air to the handheld only when the
 * operator asked for it (cfg rf_tx) AND the bench lock is open (cfg
 * tx_unlocked: hotspot_tx.h); radio.c's tx_guard still decides at key-up.
 * Sending a call heard on RF to the network is not a transmission on the
 * air: it needs the hotspot on and RELAY on, and nothing else. */
#ifndef HS_CORE_H
#define HS_CORE_H

#include <stdint.h>

/* the digital voice modes, RF and network alike */
enum hs_mode { HSM_DSTAR, HSM_DMR, HSM_YSF, HSM_P25, HSM_NXDN, HSM_M17, HSM_N };
#define HSM_BIT(m) (1u << (m))
#define HSM_ALL    ((1u << HSM_N) - 1)
/* plain FM (hs_fm.h): only ever where a call comes from on RF, never a mode
 * to send in; numbered past HSM_N so that nothing that goes through the
 * digital modes meets it */
#define HSM_FM     (HSM_N + 1)
#define HSM_RF_ALL (HSM_ALL | HSM_BIT(HSM_FM))
#define HS_CALL_FM 0x6F                 /* an FM call's HSE_BEGIN, where call_rx.h's CALL_* stand */

/* the voice codecs, numbered as call_rx.h's CI_FRAME codecs */
enum hs_codec { HSC_NONE = 0, HSC_AMBE2 = 1, HSC_DSTAR = 2, HSC_IMBE = 3, HSC_C2 = 4, HSC_PCM = 5 /* none: 20 ms of sound, 8 kHz (HSM_FM) */ };

int hs_codec_of(int mode);              /* HSC_*; HSC_NONE for an unknown mode */
const char *hs_mode_name(int mode);     /* "D-STAR", "DMR", ...; "?" */
/* call_rx.h's CALL_DSTAR .. CALL_NXDN96 -> HSM_* (HS_CALL_FM -> HSM_FM), -1 none; and back */
int hs_mode_of_call(int call_mode);
int hs_call_mode(int mode);

/* the networks a hotspot links to (one at a time) */
/* HSN_N counts the networks above it, which both link and relay on RF; the
 * tests use it as that bound. P25 and NXDN are numbered after it: what
 * goes over them depends on what is known of their packets (hs_net_voice),
 * so hs_net_mode returns -1 for them. They are appended (never inserted),
 * so saved hsx_net values keep their meaning. */
enum hs_net { HSN_OFF, HSN_DMR, HSN_YSF, HSN_M17, HSN_DEXTRA, HSN_N, HSN_P25 = HSN_N, HSN_NXDN };
int hs_net_mode(int net);               /* HSN_DMR -> HSM_DMR ...; -1 for HSN_OFF or unknown */
const char *hs_net_name(int net);       /* "DMR (Homebrew)", ...; "off" */

/* The mode (HSM_*) of the voice that may go over @net in a direction, -1
 * none. As hs_net_mode for the networks before HSN_N. A P25 reflector's
 * voice is read as published documents describe it (HS_FROM_NET); what we
 * would send to one is not shown to be right on a real reflector, and where
 * an NXDN reflector's voice is, is not published: those are closed until
 * hs_net_proven opens them (hs_net_init: when the library says so; the
 * console's "hotspot p25send on", for a bench test, until restart). There
 * is nothing to send voice to an NXDN reflector with: never open. */
enum hs_way { HS_FROM_NET, HS_TO_NET };
int hs_net_voice(int net, int way);
void hs_net_proven(int net, int way, int ok);

/* what the operator set (settings), as the core takes it */
struct hs_cfg {
    uint8_t on;                         /* the hotspot on (MENU > DV > DV GW) */
    uint8_t rf_modes;                   /* HSM_BIT()s the hotspot answers on RF */
    uint8_t net;                        /* HSN_* */
    uint8_t relay;                      /* 1: RF calls go to the network */
    uint8_t rf_tx;                      /* 1: network calls asked to go on the air */
    uint8_t rf_tx_mode;                 /* HSM_*: the mode they go on the air in */
    uint8_t tx_unlocked;                /* 1: the bench lock is open (hotspot_tx.h) */
    uint8_t xcode;                      /* 1: other-codec pairs transcoded (hs_xcode.h); else refused */
    uint8_t fm_unlocked;                /* 1: FM OUT's own bench lock is open too (hotspot_tx.h) */
    uint8_t rf_auto;                    /* 1: the RF mode is found automatically (hs_auto.h); else FIXED */
    uint8_t off_freq;                   /* 1: FREQ is set and the radio is on another: what it hears there
                                           (a repeater, say) is not for the network. The task's to fill */
};

enum hs_how { HSR_NONE, HSR_SAME, HSR_REFRAME, HSR_TRANSCODE };
enum hs_why {
    HSW_OK,
    HSW_OFF,            /* the hotspot is off */
    HSW_MODE_OFF,       /* that RF mode is not one the hotspot answers */
    HSW_NO_NET,         /* no network chosen, or not linked */
    HSW_RELAY_OFF,      /* RELAY off: RF calls stay local */
    HSW_CODEC,          /* different codecs and XCODE off: not transcoded */
    HSW_RF_TX_OFF,      /* network calls to the air not asked for: heard only */
    HSW_TX_LOCKED,      /* asked for, but the bench lock is shut */
    HSW_BAD_MODE,
    HSW_NO_ID,          /* who speaks or where to not known (no call, no DMR ID or talk group) */
    HSW_FLOOR,          /* the other side has the channel (half duplex), or its hang time */
    HSW_XC_MEM,         /* transcoding: no memory for the transcoder (the heap's floor holds) */
    HSW_XC_SLOW,        /* transcoding: a frame took too long (hs_xcode.h's CPU guard) */
    HSW_CRYPT,          /* transcoding: the call is encrypted (its voice can not be decoded) */
    HSW_PRIV,           /* DMR: the call is encrypted: never passed on */
    HSW_NOT_PROVEN,     /* this network's voice that way is not shown to be right yet (hs_net_voice) */
    HSW_OFF_FREQ,       /* RF -> network: the radio is not on SETUP's FREQ */
    HSW_N
};
const char *hs_why_text(int why);

/* how a call of codec @from's mode travels to @to's: HSR_SAME (same mode),
 * HSR_REFRAME (same codec, new framing), HSR_TRANSCODE (different codecs,
 * decoded and encoded again). Both HSM_*. */
int hs_how_between(int from, int to);

struct hs_route {
    uint8_t how;                        /* HSR_*: HSR_NONE when why != HSW_OK */
    uint8_t why;                        /* HSW_* */
    uint8_t to_mode;                    /* the mode it goes out in (HSM_*) */
};

/* an RF call in @mode: to the network or not. @linked: the network's
 * link is up. */
struct hs_route hs_route_rf(const struct hs_cfg *c, int mode, int linked);
/* a network call (in the network's mode): on the air to the handheld or
 * not. Heard on the speaker either way while the hotspot is on: this
 * says only about the transmitter. */
struct hs_route hs_route_net(const struct hs_cfg *c);

/* ------------------------------------------------------------ the channel
 * One call at a time, whichever side: the first holds the floor until it
 * ends (or its frames stop for HS_FLOOR_LOST_MS), and then for @hang_ms
 * more for its own side only, so a reply from the network is not cut by
 * the handheld's own tail and the other way round. */
#define HS_FLOOR_LOST_MS 1500

enum hs_side { HS_SIDE_NONE, HS_SIDE_RF, HS_SIDE_NET };

struct hs_floor {
    uint8_t side;                       /* who has it (HS_SIDE_*) */
    uint8_t ended;                      /* its call ended: the hang time runs */
    uint32_t last_ms;                   /* its last frame, or its end */
    uint32_t hang_ms;
    uint32_t refused;                   /* calls refused while held */
};
void hs_floor_init(struct hs_floor *f, uint32_t hang_ms);
/* @side starts a call at @now: 1 taken, 0 refused (the other side has it) */
int hs_floor_take(struct hs_floor *f, int side, uint32_t now);
void hs_floor_frame(struct hs_floor *f, int side, uint32_t now);   /* a frame of its call */
void hs_floor_end(struct hs_floor *f, int side, uint32_t now);     /* its call ended */
int hs_floor_owner(struct hs_floor *f, uint32_t now);              /* HS_SIDE_*, the time passed */

/* ------------------------------------------------------------ the calls heard */
#define HS_HEARD_N    12
#define HS_CALL_LEN   12                /* 11 characters and the 0 */
#define HS_NAME_LEN   16
#define HS_ROOM_LEN   12

/* where a station's place came from, worst first (hs_pos.h's order) */
enum hs_pos_src { HSP_NONE, HSP_PREFIX, HSP_ONLINE, HSP_CARD, HSP_SENT };

struct hs_heard {
    char call[HS_CALL_LEN];             /* "N0CALL", or "" (an ID alone) */
    char name[HS_NAME_LEN];             /* IDS.BIN's first name; "" unknown */
    uint32_t id;                        /* DMR / NXDN / P25 source ID; 0 none */
    uint32_t dst;                       /* talk group / destination ID; 0 none */
    char room[HS_ROOM_LEN];             /* reflector module, room, D-STAR UR; "" none */
    uint8_t mode;                       /* HSM_* the call came in */
    uint8_t side;                       /* HS_SIDE_RF or HS_SIDE_NET */
    uint8_t group;                      /* 1: to a group / talk group */
    uint8_t active;                     /* 1: on now */
    uint8_t pos_src;                    /* HSP_* */
    int32_t lat_e6, lon_e6;             /* valid when pos_src != HSP_NONE */
    uint32_t start_s, last_s;           /* @now_s of its start, its last frame or end */
};

struct hs_heard_list {
    struct hs_heard h[HS_HEARD_N];      /* newest first */
    int n;
    uint32_t seq;                       /* moves on with every change */
};

void hs_heard_clear(struct hs_heard_list *l);
/* a call begins: to the top (an entry with the same call or ID and side
 * moves up, its place kept). Its index (0). */
int hs_heard_start(struct hs_heard_list *l, const struct hs_heard *who, uint32_t now_s);
/* the top call's frame (@active 1) or end (0) at @now_s */
void hs_heard_touch(struct hs_heard_list *l, int active, uint32_t now_s);
/* a place for entry @i from @src: taken only if @src is better than (or
 * the same as) what it has; 1 taken */
int hs_heard_place(struct hs_heard_list *l, int i, int src, int32_t lat_e6, int32_t lon_e6);
/* how a heard station is named on the screen: the call, else "ID n" */
void hs_heard_label(const struct hs_heard *h, char *out, int size);

/* ------------------------------------------------------------ the DMR IDs
 * The hotspot's own ID on the DMR network: the operator's DMR ID, with
 * @essid 1..99 the usual nine-digit form ID x 100 + essid (several
 * hotspots of one operator); 0 if @dmr_id is not a valid ID. */
uint32_t hs_dmr_hotspot_id(uint32_t dmr_id, int essid);
#define HS_DMR_PORT 62031               /* a DMR master's own port ([H]) */
#define HS_YSF_PORT 42000               /* a YSF reflector's, an M17 one's ([V], docs/PROVENANCE.md) */
#define HS_M17_PORT 17000
/* a valid DMR subscriber ID (1 .. 16776415) */
int hs_dmr_id_ok(uint32_t id);

#endif

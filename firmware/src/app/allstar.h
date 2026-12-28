/* AllStar Link network node, the radio's side (allstar.c): the config file
 * on the card, the gate that keeps the node OFF, and the node's state, all
 * apart from any screen, radio, socket or clock. Pure (no LVGL, no RTOS, no
 * card, no sockets): tests/test_allstar.c. The wire side is crates/iax2
 * (RFC 5456 / G.711, see docs/ALLSTAR.md, docs/cloud/allstar-iax2.md); the
 * glue that owns the UDP socket, the 20 ms clock and the microphone/speaker
 * path (docs/ALLSTAR.md "What the radio side needs", steps 2, 4, 5, 6) feeds
 * this live facts and reads back what it reports.
 *
 * On RF an AllStar node is plain analog FM; only this network link is IAX2.
 * The "network node" built here talks to a node or hub over Wi-Fi with the
 * radio's own microphone and speaker, exactly as Network Terminal does
 * (app/nt.h, drivers/ptt_route.h): NOTHING here keys the radio and nothing
 * here ever asks tx_guard. The RF link node and cross-mode are designs only
 * (docs/ALLSTAR.md step 7).
 *
 * OFF by default, and refusing to connect at all until the build flag
 * AS_TERMS_OK is turned on (below). Settings live in a card file, not in the
 * four job bytes. */
#ifndef ALLSTAR_H
#define ALLSTAR_H

#include <stdint.h>

/* AllStarLink allowed it (2026-12-27, docs/ALLSTAR_TERMS.md); what is left is
 * the first link to their real servers, with Bruce present. While this is 0
 * the node never connects, whatever the card file says. Only on Bruce's word
 * is it turned to 1, in the change that records it in docs/SERVICES.md. */
#ifndef AS_TERMS_OK
#define AS_TERMS_OK 0
#endif

/* ---- the card file \SHACKBOX\CONFIG\ALLSTAR.TXT (sd_paths.h ALLSTAR_FILE,
 * SDF_ALLSTAR), key=value, one per line, the operator's own. The password
 * is masked on screen and dropped from a bug report (app/bug_report.c's
 * word list already has "password"); it is never logged. */
#define AS_HOST      48         /* the registration server: a name or address */
#define AS_PW        40         /* the node password (set in the AllStarLink portal) */
#define AS_PORT_DEF  4569       /* IAX2's standard UDP port (RFC 5456) */
#define AS_NODE_MAX  9999999u   /* node numbers run well under this */
#define AS_FAVS      6          /* FAV= lines: the nodes the operator calls */
#define AS_FAV_NAME  24

struct as_fav { uint32_t node; char name[AS_FAV_NAME]; };

struct as_cfg {
    uint8_t  on;                /* ON=1: the operator turned it on */
    uint32_t node;              /* the operator's own node number; 0 = unset */
    char     host[AS_HOST];     /* registration server host; "" = AllStarLink's (as_link.h) */
    uint16_t port;              /* UDP port, AS_PORT_DEF unless set */
    char     pw[AS_PW];         /* node password; "" = unset */
    struct as_fav fav[AS_FAVS]; /* "FAV=2000 a name" */
    int      n_fav;
    int      bad;               /* lines skipped as malformed, counted not lost */
};

/* the safe default: off, nothing set, the standard port */
void as_cfg_default(struct as_cfg *c);
/* parse @text (@len bytes) into @c (defaulted first). A blank line or one
 * starting with '#' is a comment; a line with no '=' , an unknown key, or a
 * value that does not fit or does not parse is skipped and counted in
 * c->bad (never a crash). Returns c->bad. */
int as_cfg_parse(struct as_cfg *c, const char *text, int len);
/* write @c back as the file's lines into @out (@size with the NUL). When
 * @mask_pw, the PASSWORD line shows stars, not the password (for the screen
 * and the log); 0 writes it in the clear (the card file the operator keeps).
 * Returns the bytes written without the NUL, or -1 if it would not fit. */
int as_cfg_write(const struct as_cfg *c, char *out, int size, int mask_pw);

/* ---- the gate: why the node is not connecting (its order guides setup,
 * then reveals the terms block once everything else is set). */
enum as_block {
    AS_READY = 0,       /* would register and connect (only when AS_TERMS_OK) */
    AS_OFF,             /* the operator has not turned it on (ON=0) */
    AS_NO_NODE,         /* no node number */
    AS_NO_PASSWORD,     /* no node password */
    AS_NO_WIFI,         /* Wi-Fi off or not joined */
    AS_TERMS            /* this build does not connect yet (AS_TERMS_OK) */
};

/* the live facts the gate needs from the radio */
struct as_live {
    uint8_t wifi_joined;        /* Wi-Fi on and with an address */
};

enum as_block as_gate(const struct as_cfg *c, const struct as_live *in);
const char *as_block_text(enum as_block b);     /* a plain-words line (English) */
/* 1 only when the node would actually connect: everything set AND
 * AS_TERMS_OK. Always 0 in this build. */
int as_may_connect(const struct as_cfg *c, const struct as_live *in);
/* node @node into the favorites, first (its old line goes; the last falls
 * off a full list); @name "" keeps the name it had */
void as_fav_add(struct as_cfg *c, uint32_t node, const char *name);

/* ---- the node's state, mapped from the wire side's two state machines so
 * the page has one word to show. The two inputs are the registrant and call
 * state codes from crates/iax2's FFI (sbx_iax2_reg_state() and
 * sbx_iax2_call_state(), shackbox_iax2.h SBX_IAX2_STATE_*); -1 means "not
 * created". The glue passes them straight in. The numeric values are mirrored
 * here as AS_ST_* so this stays pure (no FFI header, like app/net_voice.c);
 * tests/test_allstar.c checks the mapping against those values. */
enum {
    AS_ST_NONE          = -1,
    AS_ST_IDLE          = 0,
    AS_ST_CALLING       = 1,
    AS_ST_AUTHENTICATING = 2,
    AS_ST_RINGING       = 3,
    AS_ST_ACCEPTED      = 4,
    AS_ST_UP            = 5,
    AS_ST_HUNGUP        = 6,
    AS_ST_REJECTED      = 7,
    AS_ST_FAILED        = 8,
    AS_ST_REQUESTING    = 9,
    AS_ST_REGISTERED    = 10
};

enum as_node_state {
    AS_NS_OFFLINE,      /* not connecting (the gate blocks, or nothing created) */
    AS_NS_REGISTERING,  /* registering with the server */
    AS_NS_REGISTERED,   /* registered, waiting for or between calls */
    AS_NS_RINGING,      /* a call is being set up (either direction) */
    AS_NS_UP,           /* in a call: audio flows to the speaker and from the mic */
    AS_NS_FAILED        /* registration or a call was rejected or failed */
};

enum as_node_state as_node_from(int reg_state, int call_state);
const char *as_node_text(enum as_node_state s);         /* a plain-words line (English) */

/* ---- the one media frame the network node carries: 20 ms of 8 kHz G.711
 * mu-law (RFC 5456 / what AllStar uses), so 160 samples = 160 bytes a frame.
 * The glue encodes the microphone with sbx_iax2_ulaw_encode and plays the
 * speaker from sbx_iax2_ulaw_decode (shackbox_iax2.h). */
#define AS_FRAME_MS      20
#define AS_FRAME_RATE    8000
#define AS_FRAME_SAMPLES ((AS_FRAME_RATE / 1000) * AS_FRAME_MS)   /* 160 */
#define AS_FRAME_BYTES   AS_FRAME_SAMPLES                          /* mu-law: 1 byte/sample */

#endif

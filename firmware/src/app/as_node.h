/* AllStar Link: this radio as a node that calls out (as_node.c). Registers
 * the operator's own node, finds the other one, calls it and carries the
 * voice both ways, 20 ms of 8 kHz at a time. It puts allstar.h (the file and
 * the gate), as_link.h (registration, DNS, link messages) and crates/iax2
 * (the wire) together; the socket, the HTTPS link, the clock and the sound
 * are the caller's (as_run.c; tests/test_as_node.c has its own).
 *
 * It only calls out, so no port of the operator's router has to be opened:
 * a router lets the answers to what was sent back in. A call from another
 * node is not taken.
 *
 * NOTHING HERE KEYS THE TRANSMITTER. The operator's own voice goes to the
 * network only (docs/NET_TERMINAL.md has the same rule).
 *
 * One task calls everything here. */
#ifndef AS_NODE_H
#define AS_NODE_H

#include <stdint.h>
#include "allstar.h"
#include "as_link.h"

#define AS_LOCAL_CALL  1701             /* our call number (RFC 5456: 1..32767) */
#define AS_TALK_MAX_MS 180000u          /* a talk at most, as the network's own time-out timers */
#define AS_MIC_LOST_MS 1000u            /* no microphone that long: the talk ends */

enum as_phase {
    ASP_IDLE,
    ASP_REGISTER,                       /* waiting for the registration */
    ASP_LOOKUP,                         /* the other node's address asked (DNS) */
    ASP_CALL,                           /* calling it */
    ASP_UP,                             /* linked */
    ASP_N
};
enum as_end {                           /* why it is not linked (any more) */
    ASE_NONE,
    ASE_BY_US,
    ASE_NO_NET,                         /* Wi-Fi went, or the look-up got no answer */
    ASE_REG_REFUSED,                    /* the node number or its password */
    ASE_REG_NOT_ALLOWED,
    ASE_REG_FAILED,                     /* the registration server not reached */
    ASE_NO_NODE,                        /* no such node on line */
    ASE_NO_ANSWER,                      /* it did not answer */
    ASE_REFUSED,                        /* it refused the call */
    ASE_BY_THEM,                        /* it ended the link */
    ASE_LOST,                           /* it stopped answering */
    ASE_N
};
enum as_talk_why {                      /* why a talk does not start, or ended */
    AST_OK, AST_NOT_UP, AST_TX_OFF, AST_RF_BUSY, AST_TIMEOUT, AST_NO_MIC, AST_N
};

struct as_node_io {
    void *arg;
    /* the one UDP socket to @host (or @ip when not 0, host order), @port */
    void (*open)(void *arg, const char *host, uint32_t ip, uint16_t port);
    void (*close)(void *arg);
    int (*ready)(void *arg);            /* 1 open, 0 not yet, -1 the name not found */
    int (*send)(void *arg, const uint8_t *p, int n);
    uint32_t (*dns)(void *arg);         /* the network's DNS server, 0 none */
    /* the registration's HTTPS request started (as_reg_build): as_node_reg
     * is called with what came of it. 0, or -1 not now */
    int (*reg)(void *arg);
    void (*play)(void *arg, const int16_t *pcm, int n);    /* what was heard, 8 kHz */
};

struct as_node {
    struct as_node_io io;
    struct as_cfg cfg;
    uint8_t phase, end, want, talking, talk_why, reg_busy, reg_ok, opened, tried_name;
    uint8_t reg_fails;
    uint32_t to;                        /* the node called */
    uint32_t t0, reg_at, reg_since, ping_at, heard_at, dns_at;
    uint16_t dns_id;
    uint8_t dns_tries;
    struct as_srv srv;
    /* the talk */
    uint32_t talk_t0, mic_at, voice_ts;
    uint32_t rx_frames, tx_frames, up_t0;
    char message[64];                   /* the last words for people (M) */
};

void as_node_init(struct as_node *n, const struct as_node_io *io);
/* the config changed (the page): the next connection uses it */
void as_node_cfg(struct as_node *n, const struct as_cfg *c);
/* link to node @to: 0, or -1 the gate (allstar.h) says no or @to is not a
 * node to call */
int as_node_connect(struct as_node *n, uint32_t to, const struct as_live *live, uint32_t now);
void as_node_disconnect(struct as_node *n, uint32_t now);
/* every 20 ms or so */
void as_node_tick(struct as_node *n, const struct as_live *live, uint32_t now);
/* a datagram from the peer */
void as_node_rx(struct as_node *n, const uint8_t *p, int len, uint32_t now);
/* the registration's end: @ok 0 no answer came, else @r and its refresh */
void as_node_reg(struct as_node *n, int ok, enum as_reg r, uint32_t refresh_s, uint32_t now);
/* the PTT: @down 1 pressed, 0 let go. @tx_on: SET > Function > Transmit is
 * ON (the operator's "nothing goes out"); @rf: the radio is on the air.
 * 1 a talk starts, 0 not */
int as_node_ptt(struct as_node *n, int down, int tx_on, int rf, uint32_t now);
/* the time passing on a talk: its limits */
void as_node_talk_tick(struct as_node *n, int tx_on, int rf, uint32_t now);
/* 20 ms (AS_FRAME_SAMPLES) of the operator's voice */
void as_node_voice(struct as_node *n, const int16_t *pcm, uint32_t now);
int as_node_heard(const struct as_node *n, uint32_t now);      /* 1: someone is talking to us now */

const char *as_phase_text(int phase);   /* plain words (English) for the console */
const char *as_end_text(int end);
const char *as_talk_text(int why);

#endif

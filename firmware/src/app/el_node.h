/* EchoLink: signing in, the list of stations, one contact (el_node.c). It
 * puts echolink.h (the file and the gate) and crates/echolink (the bytes)
 * together; the sockets, the clock and the sound are the caller's (el_run.c;
 * tests/test_el_node.c has its own, and a far station).
 *
 * - The operator looks for a station, or calls one: only then does it sign
 *   in. It signs in again every 5 minutes while in use and signs out after
 *   10 minutes of nothing.
 * - The list is long: it is read as it comes and what was looked for is
 *   kept. A station to be called is always looked up again if its address
 *   is not fresh.
 * - It only calls out: a station that calls us gets no answer.
 * - A refused password is not sent again until the operator changes
 *   something.
 *
 * NOTHING HERE KEYS THE TRANSMITTER, and no other voice network's sound can
 * come in or go out. One task calls everything here. */
#ifndef EL_NODE_H
#define EL_NODE_H

#include <stdint.h>
#include "echolink.h"
#include "shackbox_echolink.h"

#define EL_FOUND        20              /* stations kept of a search */
#define EL_AGAIN_MS     300000u         /* signed in again */
#define EL_IDLE_MS      600000u         /* unused that long: signed out */
#define EL_FRESH_MS     120000u         /* an address of the list is good that long */
#define EL_LIST_MS      8000u           /* the list at most that often */

enum el_phase { ELP_IDLE, ELP_SIGN_IN, ELP_LIST, ELP_CALL, ELP_UP, ELP_N };
enum el_end {                           /* why it is idle */
    ELE_NONE,
    ELE_BY_US,
    ELE_NO_NET,                         /* Wi-Fi went, or no socket */
    ELE_NO_DIR,                         /* no directory server answered */
    ELE_LOGIN,                          /* it did not take the call sign (not validated?) */
    ELE_PASSWORD,
    ELE_NOT_FOUND,                      /* the station is not on line */
    ELE_NO_ANSWER,
    ELE_REFUSED,
    ELE_BY_THEM,
    ELE_LOST,
    ELE_LISTED,                         /* a search ended well */
    ELE_N
};
enum el_talk {                          /* why a talk does not start, or ended: the library's, and ours */
    ELT_OK, ELT_NOT_UP, ELT_WAIT, ELT_TOO_LONG, ELT_NO_MIC, ELT_TX_OFF, ELT_RF_BUSY, ELT_N
};

struct el_node_io {
    void *arg;
    /* the directory: one TCP connection */
    int (*tcp_open)(void *arg, const char *host, uint16_t port);       /* 0, -1 in use by something else */
    int (*tcp_state)(void *arg);        /* 0 opening, 1 open, 2 they closed it (what came is still read), -1 failed */
    int (*tcp_write)(void *arg, const uint8_t *p, int n);      /* bytes taken */
    int (*tcp_read)(void *arg, uint8_t *p, int cap);
    void (*tcp_close)(void *arg);
    /* the station at @ip (host order): the two UDP sockets */
    int (*udp_open)(void *arg, uint32_t ip);   /* 0, or -1 */
    void (*udp_close)(void *arg);
    int (*udp_ready)(void *arg);
    void (*udp_send)(void *arg, int control, const uint8_t *p, int n);
    void (*play)(void *arg, const int16_t *pcm, int n);        /* heard, 8 kHz */
    int (*minutes)(void *arg);          /* the local time, minutes since midnight */
};

struct el_node {
    struct el_node_io io;
    struct el_cfg cfg;
    char my[EL_CALL];                   /* our call sign */
    uint8_t phase, end;
    uint8_t job, sent, srv, srv_n, signed_in, refused;
    uint8_t want;                       /* 1 look for @what, 2 call it */
    uint8_t calling, started, linger;
    uint8_t talk_why;
    char what[EL_CALL];                 /* looked for, or called */
    uint32_t t0, read_at, signed_at, used_at, list_at, linger_at, dial_at, up_at, talk_at;
    uint8_t listed;                     /* list_at is set */
    uint8_t reply[4];
    uint8_t n_reply;
    /* a search's stations; count changes with each */
    struct sbx_el_entry found[EL_FOUND];
    uint32_t n_found, stations, found_at, finds;
    char found_for[EL_CALL];
    struct sbx_el_status s;             /* the contact's, at the last tick */
};

void el_node_init(struct el_node *n, const struct el_node_io *io);
/* the file changed: a contact goes on, the next sign-in uses it */
void el_node_cfg(struct el_node *n, const struct el_cfg *c, const char *station);
/* look for stations: a part of a call sign, a place, a node number. 0, or
 * -1 the gate */
int el_node_search(struct el_node *n, const char *what, int wifi, uint32_t now);
/* call @call (a contact there is ends first): 0, or -1 the gate, or no
 * call sign */
int el_node_connect(struct el_node *n, const char *call, int wifi, uint32_t now);
void el_node_disconnect(struct el_node *n, uint32_t now);
void el_node_tick(struct el_node *n, int wifi, uint32_t now);   /* every 10 ms or so */
void el_node_rx(struct el_node *n, int control, const uint8_t *p, int len, uint32_t now);
/* the PTT: @tx_on SET > Function > Transmit is ON (the operator's "nothing
 * goes out"), @rf the radio is on the air. 1 a talk is on */
int el_node_ptt(struct el_node *n, int down, int tx_on, int rf, uint32_t now);
void el_node_talk_tick(struct el_node *n, int tx_on, int rf, uint32_t now);
void el_node_voice(struct el_node *n, const int16_t *pcm, uint32_t now);        /* SBX_EL_FRAME samples */

const char *el_phase_text(int phase);   /* English, for the console */
const char *el_end_text(int end);
const char *el_talk_text(int why);

#endif

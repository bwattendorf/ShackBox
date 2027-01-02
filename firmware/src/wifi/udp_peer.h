/* A UDP socket to a peer (udp_peer.c), for the hotspot (app/hotspot.c):
 * the smallest send and receive the Wi-Fi layer needs for it. Peer 0 is
 * the hotspot's first network, as it always was; peers 1 and 2 are its
 * second and third (hs_nets.h), their memory (about 2.6 KB each, the
 * packets waiting) lent from the heap when first opened, and kept.
 *
 * Sockets: the Wi-Fi chip has 16 in all (SL_MAX_SOCKETS), and the web
 * server alone may hold 9 (its listener and 8 connections). A socket the
 * chip does not give is not an error to insist on: no_socket is set, the
 * peer waits as after a failed name lookup, and the hotspot says so.
 *
 * Any task asks (udp_peer_open, udp_peer_send, udp_peer_close); the Wi-Fi
 * task, which alone calls SimpleLink, does it in udp_peer_poll(): finds the
 * peer's address (the NWP's DNS client, sl_NetAppDnsGetHostByName, unless
 * an address was given), opens a non-blocking UDP socket bound to the
 * local port asked for, sends what is queued and hands each datagram that
 * comes from the peer's address and port to the receiver, from the Wi-Fi
 * task. Datagrams from anyone else are dropped. A name not found is asked
 * again after 5 s, then 10, 20, ... at most 60 s; the socket is closed
 * when the network goes (and opened again when it is back). */
#ifndef UDP_PEER_H
#define UDP_PEER_H

#include <stdint.h>

#define UDP_PEER_MAX_OUT 304            /* bytes: the longest datagram sent (DMR Homebrew RPTC, 302) */
#define UDP_PEER_MAX_IN  200            /* bytes: longer ones are dropped (a YSFD may be 200) */
#define UDP_PEER_BIG_IN  1472           /* ... from peer 3 on: a hub's list of its nodes is one long IAX2 text */

enum udp_peer_state {
    UDPP_CLOSED,        /* not asked for */
    UDPP_NO_NET,        /* asked for; no network address */
    UDPP_RESOLVING,     /* the peer's name being looked up */
    UDPP_NO_ADDRESS,    /* the name not found (or no socket): again later */
    UDPP_OPEN,          /* the socket open, the peer's address known */
};

/* the receiver: called from the Wi-Fi task, @p valid during the call only */
typedef void (*udp_peer_rx_fn)(const uint8_t *p, int n);

/* any task: the peer @host (a name, or "" with @ip, host order), its
 * @port, our @local_port; a change of any closes the socket first */
void udp_peer_open(const char *host, uint32_t ip, uint16_t port, uint16_t local_port, udp_peer_rx_fn rx);
void udp_peer_close(void);
/* the same for peer @k, 0..UDP_PEERS - 1 (0: the ones above and below).
 * udp_peer_open_n: 1, or 0 no memory for it (nothing asked) */
#define UDP_PEERS 7                     /* 3: AllStar's (as_run.c); 4 and 5: EchoLink's (el_run.c); 6: a password's TEST (hs_login.c) */
int udp_peer_open_n(int k, const char *host, uint32_t ip, uint16_t port, uint16_t local_port, udp_peer_rx_fn rx);
void udp_peer_close_n(int k);
int udp_peer_send_n(int k, const void *p, int n);
int udp_peer_idle_n(int k);
/* any task: a datagram queued for the peer; 0 if the queue is full, it is
 * too long, or the socket is not asked for */
int udp_peer_send(const void *p, int n);
int udp_peer_idle(void);                /* 1: nothing queued to send */

struct udp_peer_info {
    enum udp_peer_state state;
    uint32_t ip;                        /* the peer's, host order; 0 unknown */
    uint32_t retry_ms;                  /* UDPP_NO_ADDRESS: to the next try */
    uint32_t sent, received, dropped;
    int no_socket;                      /* UDPP_NO_ADDRESS: the name is known, the chip had no socket free */
};
void udp_peer_info(struct udp_peer_info *i);
void udp_peer_info_n(int k, struct udp_peer_info *i);
int udp_peer_any(void);                 /* 1: any peer is asked for (any task) */

/* the Wi-Fi task */
int udp_peer_poll(int have_ip);         /* 1 if data moved: call again soon */
void udp_peer_lost(void);               /* the module stopped: its sockets are gone */

#endif

/* PSKReporter's UDP sender (udp_psk.c): one datagram at a time to
 * report.pskreporter.info port 4739 (shackbox_pskreport.h's
 * SBX_PSK_REP_HOST, SBX_PSK_REP_PORT), always from the same local port
 * while the network stays (PSKReporter keys the record formats it has
 * cached on our address and port). Send only: nothing that comes back is
 * read. For app/pskrep.h; nothing transmitted on the air.
 *
 * Any task asks (udp_psk_want, udp_psk_claim, udp_psk_commit); the Wi-Fi
 * task, which alone calls SimpleLink, does it in udp_psk_poll(): the name
 * looked up by the NWP's DNS client (again after 5 s, 10, 20 ... at most
 * 60 s when not found), a non-blocking UDP socket opened, the datagram
 * sent, the buffer given back. The socket is closed when the network goes
 * or nobody wants it, and opened again when it is back: udp_psk_opened()
 * counts the openings, so the sender can send the record formats again. */
#ifndef UDP_PSK_H
#define UDP_PSK_H

#include <stdint.h>

#define UDP_PSK_MAX 1400                /* SBX_PSK_REP_MAX_DATAGRAM */
#define UDP_PSK_LOCAL_PORT 4739         /* ours, kept; any free one if it is taken */

/* any task: the socket wanted (1) or not (0: closed, a datagram waiting dropped) */
void udp_psk_want(int on);
/* any task: the buffer, when no datagram waits in it (and the socket is
 * wanted and open); else 0. Fill it, then udp_psk_commit */
uint8_t *udp_psk_claim(void);
/* any task: the claimed buffer's @n bytes to send (0: nothing, given back) */
void udp_psk_commit(int n);
/* the socket's openings so far (each a new source port, perhaps) */
uint32_t udp_psk_opened(void);

struct udp_psk_info {
    int open;                           /* the socket open, the server's address known */
    uint32_t sent, failed;              /* datagrams sent; sends refused by the NWP */
};
void udp_psk_info(struct udp_psk_info *i);

/* the Wi-Fi task */
int udp_psk_poll(int have_ip);          /* 1 if a datagram went: call again soon */
void udp_psk_lost(void);                /* the module stopped: its sockets are gone */

#endif

/* One UDP socket for broadcasts on the local network (udp_bcast.c), for
 * MENU > DIGITAL > FIELD DAY's shared log (app/fd_net.h): every station in
 * the tent hears every other's datagrams.
 *
 * Any task asks (udp_bcast_open, udp_bcast_send, udp_bcast_recv,
 * udp_bcast_close); the Wi-Fi task, which alone calls SimpleLink, does it
 * in udp_bcast_poll(): a non-blocking UDP socket bound to the port, the
 * queued datagrams sent to the network's broadcast address (from the
 * station's address and mask; 255.255.255.255 if they are not known) on
 * that port, and every datagram that comes to the port queued for
 * udp_bcast_recv. Both queues are small and drop when full (the field day
 * log asks again for what it missed). The socket is closed when the
 * network goes, and opened again when it is back. Nothing but bytes: no
 * radio, nothing transmitted on the air. */
#ifndef UDP_BCAST_H
#define UDP_BCAST_H

#include <stdint.h>

#define UDP_BCAST_MAX 96                /* bytes: the longest datagram, either way */

/* any task: the socket on @port (a change closes it first), or none */
void udp_bcast_open(uint16_t port);
void udp_bcast_close(void);
/* any task: a datagram queued to broadcast; 0 if the queue is full, it is
 * too long, or the socket is not asked for */
int udp_bcast_send(const void *p, int n);
/* any task: the oldest datagram heard into @p, its length; 0 none */
int udp_bcast_recv(void *p, int cap);

struct udp_bcast_info {
    int open;                           /* the socket is open */
    uint32_t sent, received, dropped;   /* dropped: a queue full, too long */
};
void udp_bcast_info(struct udp_bcast_info *i);

/* the Wi-Fi task */
int udp_bcast_poll(int have_ip);        /* 1 if data moved: call again soon */
void udp_bcast_lost(void);              /* the module stopped: its sockets are gone */

#endif

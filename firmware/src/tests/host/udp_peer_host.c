/* A host (POSIX sockets) stand-in for wifi/udp_peer.c, so the firmware's
 * real hotspot task (app/hotspot.c) can reach a server on 127.0.0.1 over a
 * real UDP socket. The Wi-Fi hardware is faked; the socket is real.
 *
 * The one difference from the radio: the local source port the hotspot asks
 * for (it passes the peer's port as the local port too) is ignored, and an
 * ephemeral port is bound instead. On the radio the radio and the server are
 * different hosts, so an equal local and remote port is fine; on 127.0.0.1
 * both ends share the host, so binding the server's well-known port a second
 * time would clash. Reflectors reply to the source address and port, so an
 * ephemeral source port is correct.
 *
 * udp_peer_poll() is called by the test's pump loop (standing in for the
 * Wi-Fi task): it hands each datagram from the peer to the receiver. Sends
 * go out at once (the queue is always idle), which is enough for the
 * hotspot's "send the unlink then wait to be idle" path. Three peers
 * (udp_peer.h UDP_PEERS), a socket each; udp_peer_host_full stands for the
 * Wi-Fi chip with no socket left for peers 1 and 2. */
#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#include "udp_peer.h"

/* a local zero fill, so this file needs no <string.h> (which clashes with
 * the test's -Dmemset=lib_memset) */
static void zero(void *p, unsigned n)
{
    unsigned char *b = p;

    while (n--)
        *b++ = 0;
}

static struct {
    int fd;                             /* the socket + 1; 0 none */
    udp_peer_rx_fn rxcb;
    struct sockaddr_in peer;
    enum udp_peer_state st;
    uint32_t sent_n, recv_n, drop_n, peer_ip;
    int no_socket;
    /* what was asked for: the same again changes nothing, as on the radio */
    char host[40];
    uint32_t ip;
    uint16_t port;
} P[UDP_PEERS];
int udp_peer_host_full;                 /* 1: no socket to be had for peers 1, 2 */
uint32_t udp_peer_host_rptk[UDP_PEERS]; /* DMR login digests (RPTK) sent */

static int resolve(int k, const char *host, uint32_t ip, uint16_t port)
{
    zero(&P[k].peer, sizeof P[k].peer);
    P[k].peer.sin_family = AF_INET;
    P[k].peer.sin_port = htons(port);
    if (ip) {
        P[k].peer.sin_addr.s_addr = htonl(ip);
        P[k].peer_ip = ip;
        return 1;
    }
    struct addrinfo hints, *res = 0;

    zero(&hints, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host && host[0] ? host : "127.0.0.1", 0, &hints, &res) || !res)
        return 0;
    P[k].peer.sin_addr = ((struct sockaddr_in *)res->ai_addr)->sin_addr;
    P[k].peer_ip = ntohl(P[k].peer.sin_addr.s_addr);
    freeaddrinfo(res);
    return 1;
}

static int same(int k, const char *host, uint32_t ip, uint16_t port, udp_peer_rx_fn rx)
{
    int i = 0;

    if (P[k].st == UDPP_CLOSED || P[k].ip != ip || P[k].port != port || P[k].rxcb != rx || (udp_peer_host_full && k) != P[k].no_socket)
        return 0;
    for (; host && host[i] && i < 39; i++)
        if (host[i] != P[k].host[i])
            return 0;
    return !P[k].host[i];
}

int udp_peer_open_n(int k, const char *host, uint32_t ip, uint16_t port, uint16_t local_port, udp_peer_rx_fn rx)
{
    int fd;

    (void)local_port;                   /* ephemeral on the host; see the file comment */
    if (k < 0 || k >= UDP_PEERS)
        return 0;
    if (same(k, host, ip, port, rx))
        return 1;
    udp_peer_close_n(k);
    P[k].rxcb = rx;
    P[k].ip = ip;
    P[k].port = port;
    P[k].no_socket = udp_peer_host_full && k;
    for (int i = 0; host && host[i] && i < 39; i++)
        P[k].host[i] = host[i];
    P[k].st = UDPP_NO_ADDRESS;
    if (P[k].no_socket || !resolve(k, host, ip, port))
        return 1;
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0)
        return 1;
    fcntl(fd, F_SETFL, O_NONBLOCK);
    int big = 1 << 20;
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
    /* bind an ephemeral loopback port, then connect to the peer */
    struct sockaddr_in me;
    zero(&me, sizeof me);
    me.sin_family = AF_INET;
    me.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    me.sin_port = 0;
    if (bind(fd, (struct sockaddr *)&me, sizeof me) ||
        connect(fd, (struct sockaddr *)&P[k].peer, sizeof P[k].peer)) {
        close(fd);
        return 1;
    }
    P[k].fd = fd + 1;
    P[k].st = UDPP_OPEN;
    return 1;
}

void udp_peer_close_n(int k)
{
    if (k < 0 || k >= UDP_PEERS)
        return;
    if (P[k].fd)
        close(P[k].fd - 1);
    P[k].fd = 0;
    P[k].rxcb = 0;
    P[k].no_socket = 0;
    zero(P[k].host, sizeof P[k].host);
    P[k].st = UDPP_CLOSED;
}

int udp_peer_send_n(int k, const void *p, int n)
{
    if (k < 0 || k >= UDP_PEERS || !P[k].fd || n <= 0 || n > UDP_PEER_MAX_OUT)
        return 0;
    const char *t = p;

    if (n == 40 && t[0] == 'R' && t[1] == 'P' && t[2] == 'T' && t[3] == 'K')
        udp_peer_host_rptk[k]++;
    ssize_t w = send(P[k].fd - 1, p, (size_t)n, 0);
    if (w == n) {
        P[k].sent_n++;
        return 1;
    }
    return 0;
}

int udp_peer_idle_n(int k)
{
    (void)k;
    return 1;                           /* sends go out at once */
}

void udp_peer_info_n(int k, struct udp_peer_info *i)
{
    zero(i, sizeof *i);
    if (k < 0 || k >= UDP_PEERS)
        return;
    i->state = P[k].st;
    i->ip = P[k].st == UDPP_OPEN ? P[k].peer_ip : 0;
    i->sent = P[k].sent_n;
    i->received = P[k].recv_n;
    i->dropped = P[k].drop_n;
    i->no_socket = P[k].no_socket;
}

int udp_peer_any(void)
{
    for (int k = 0; k < UDP_PEERS; k++)
        if (P[k].st != UDPP_CLOSED)
            return 1;
    return 0;
}

static int poll_one(int k)
{
    uint8_t b[UDP_PEER_MAX_IN + 64];
    int moved = 0;

    while (P[k].fd) {
        ssize_t n = recv(P[k].fd - 1, b, sizeof b, 0);

        if (n <= 0)
            break;
        if (n > UDP_PEER_MAX_IN) {
            P[k].drop_n++;
            continue;
        }
        P[k].recv_n++;
        moved = 1;
        if (P[k].rxcb)
            P[k].rxcb(b, (int)n);
    }
    return moved;
}

int udp_peer_poll(int have_ip)
{
    int moved = 0;

    (void)have_ip;
    for (int k = 0; k < UDP_PEERS; k++)
        moved |= poll_one(k);
    return moved;
}

void udp_peer_lost(void)
{
    for (int k = 0; k < UDP_PEERS; k++)
        udp_peer_close_n(k);
}

/* peer 0 */
void udp_peer_open(const char *host, uint32_t ip, uint16_t port, uint16_t local_port, udp_peer_rx_fn rx)
{
    udp_peer_open_n(0, host, ip, port, local_port, rx);
}
void udp_peer_close(void) { udp_peer_close_n(0); }
int udp_peer_send(const void *p, int n) { return udp_peer_send_n(0, p, n); }
int udp_peer_idle(void) { return 1; }
void udp_peer_info(struct udp_peer_info *i) { udp_peer_info_n(0, i); }

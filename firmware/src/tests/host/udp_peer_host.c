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
 * hotspot's "send the unlink then wait to be idle" path. */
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

static int fd = -1;
static udp_peer_rx_fn rxcb;
static struct sockaddr_in peer;
static enum udp_peer_state st = UDPP_CLOSED;
static uint32_t sent_n, recv_n, drop_n, peer_ip;

static int resolve(const char *host, uint32_t ip, uint16_t port)
{
    zero(&peer, sizeof peer);
    peer.sin_family = AF_INET;
    peer.sin_port = htons(port);
    if (ip) {
        peer.sin_addr.s_addr = htonl(ip);
        peer_ip = ip;
        return 1;
    }
    struct addrinfo hints, *res = 0;

    zero(&hints, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host && host[0] ? host : "127.0.0.1", 0, &hints, &res) || !res)
        return 0;
    peer.sin_addr = ((struct sockaddr_in *)res->ai_addr)->sin_addr;
    peer_ip = ntohl(peer.sin_addr.s_addr);
    freeaddrinfo(res);
    return 1;
}

void udp_peer_open(const char *host, uint32_t ip, uint16_t port, uint16_t local_port, udp_peer_rx_fn rx)
{
    (void)local_port;                   /* ephemeral on the host; see the file comment */
    udp_peer_close();
    rxcb = rx;
    if (!resolve(host, ip, port)) {
        st = UDPP_NO_ADDRESS;
        return;
    }
    fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        st = UDPP_NO_ADDRESS;
        return;
    }
    fcntl(fd, F_SETFL, O_NONBLOCK);
    int big = 1 << 20;
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
    /* bind an ephemeral loopback port, then connect to the peer */
    struct sockaddr_in me;
    zero(&me, sizeof me);
    me.sin_family = AF_INET;
    me.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    me.sin_port = 0;
    if (bind(fd, (struct sockaddr *)&me, sizeof me) || connect(fd, (struct sockaddr *)&peer, sizeof peer)) {
        close(fd);
        fd = -1;
        st = UDPP_NO_ADDRESS;
        return;
    }
    st = UDPP_OPEN;
}

void udp_peer_close(void)
{
    if (fd >= 0)
        close(fd);
    fd = -1;
    rxcb = 0;
    st = UDPP_CLOSED;
}

int udp_peer_send(const void *p, int n)
{
    if (fd < 0 || n <= 0 || n > UDP_PEER_MAX_OUT)
        return 0;
    ssize_t w = send(fd, p, (size_t)n, 0);
    if (w == n) {
        sent_n++;
        return 1;
    }
    return 0;
}

int udp_peer_idle(void)
{
    return 1;                           /* sends go out at once */
}

void udp_peer_info(struct udp_peer_info *i)
{
    zero(i, sizeof *i);
    i->state = st;
    i->ip = st == UDPP_OPEN ? peer_ip : 0;
    i->sent = sent_n;
    i->received = recv_n;
    i->dropped = drop_n;
}

int udp_peer_poll(int have_ip)
{
    uint8_t b[UDP_PEER_MAX_IN + 64];
    int moved = 0;

    (void)have_ip;
    if (fd < 0)
        return 0;
    for (;;) {
        ssize_t n = recv(fd, b, sizeof b, 0);

        if (n <= 0)
            break;
        if (n > UDP_PEER_MAX_IN) {
            drop_n++;
            continue;
        }
        recv_n++;
        moved = 1;
        if (rxcb)
            rxcb(b, (int)n);
    }
    return moved;
}

void udp_peer_lost(void)
{
    udp_peer_close();
}

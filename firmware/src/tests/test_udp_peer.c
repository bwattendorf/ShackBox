/* wifi/udp_peer.c's queue on a pretended Wi-Fi chip: what was queued for
 * one host never goes to the next one (a DMR login's digest among it), and
 * what is queued for the next is not lost. */
#include "host.h"
#include "lib.h"
#include "rtos.h"
#include "../wifi/udp_peer.c"

#define A 0x0A000001u
#define B 0x0A000002u

static struct { uint32_t to; uint16_t port; uint8_t tag; } sent[64];
static int sent_n, busy, next_sd = 1;
static void (*in_send)(void);           /* another task's request while a packet goes out */
void nwp_wake(void) {}
_i16 sl_Socket(_i16 d, _i16 t, _i16 p) { (void)d; (void)t; (void)p; return (_i16)next_sd++; }
_i16 sl_Close(_i16 sd) { (void)sd; return 0; }
_i16 sl_Bind(_i16 sd, const SlSockAddr_t *a, _i16 n) { (void)sd; (void)a; (void)n; return 0; }
_i16 sl_SetSockOpt(_i16 sd, _i16 l, _i16 o, const void *v, SlSocklen_t n) { (void)sd; (void)l; (void)o; (void)v; (void)n; return 0; }
_i16 sl_RecvFrom(_i16 sd, void *p, _i16 n, _i16 f, SlSockAddr_t *a, SlSocklen_t *l) { (void)sd; (void)p; (void)n; (void)f; (void)a; (void)l; return SL_ERROR_BSD_EAGAIN; }
_i16 sl_NetAppDnsGetHostByName(_i8 *h, _u16 n, _u32 *ip, uint8_t f) { (void)n; (void)f; *ip = h[0] == 'a' ? A : B; return 0; }
_i16 sl_SendTo(_i16 sd, const void *p, _i16 n, _i16 f, const SlSockAddr_t *to, SlSocklen_t tn)
{
    const SlSockAddrIn_t *a = (const SlSockAddrIn_t *)to;
    void (*other)(void) = in_send;

    (void)sd; (void)f; (void)tn;
    if (busy)
        return SL_ERROR_BSD_EAGAIN;
    if (sent_n < 64) {
        sent[sent_n].to = a->sin_addr.s_addr;
        sent[sent_n].port = a->sin_port;
        sent[sent_n++].tag = *(const uint8_t *)p;
    }
    in_send = 0;
    if (other)
        other();
    return n;
}

static void put(int k, uint8_t tag) { CHECK(udp_peer_send_n(k, &tag, 1)); }

/* each packet went to the host it was queued for: tag 1x host A, 2x host B */
static void right_hosts(void)
{
    for (int i = 0; i < sent_n; i++)
        CHECK_EQ(sent[i].to, sent[i].tag >> 4 == 1 ? A : B);
}

static int went(uint8_t tag)
{
    int n = 0;

    for (int i = 0; i < sent_n; i++)
        n += sent[i].tag == tag;
    return n;
}

static void moves_mid_send(void)
{
    udp_peer_close_n(0);
    udp_peer_open_n(0, "b", 0, 62031, 0, 0);
    put(0, 0x25);
}

int main(void)
{
    for (int k = 0; k < UDP_PEERS; k++) {
        sent_n = 0;
        /* the chip busy: a login's packet for A waits; the server is changed */
        udp_peer_open_n(k, "a", 0, 62031, 0, 0);
        put(k, 0x11);
        busy = 1;
        udp_peer_poll(1);
        busy = 0;
        udp_peer_close_n(k);
        udp_peer_open_n(k, "b", 0, 62031, 0, 0);
        put(k, 0x21);
        CHECK(!udp_peer_idle_n(k));
        udp_peer_poll(1);
        right_hosts();
        CHECK_EQ(went(0x11), 0);
        CHECK_EQ(went(0x21), 1);
        CHECK(udp_peer_idle_n(k));
        /* no Wi-Fi while it is changed, and without a close between */
        put(k, 0x22);
        udp_peer_poll(0);
        udp_peer_open_n(k, "a", 0, 62031, 0, 0);
        put(k, 0x12);
        udp_peer_poll(0);
        udp_peer_poll(1);
        right_hosts();
        CHECK_EQ(went(0x22), 0);
        CHECK_EQ(went(0x12), 1);
        /* the same again changes nothing, and nothing waiting is lost */
        put(k, 0x13);
        udp_peer_open_n(k, "a", 0, 62031, 0, 0);
        udp_peer_poll(1);
        CHECK_EQ(went(0x13), 1);
        /* a close alone: what waited is dropped, as before */
        put(k, 0x14);
        udp_peer_close_n(k);
        udp_peer_poll(1);
        CHECK_EQ(went(0x14), 0);
        CHECK(udp_peer_idle_n(k));
    }
    /* the server changed while a packet is going out: the old ones still
       go to the old host, the new one waits for its own */
    sent_n = 0;
    udp_peer_open_n(0, "a", 0, 62031, 0, 0);
    put(0, 0x15);
    put(0, 0x16);
    in_send = moves_mid_send;
    udp_peer_poll(1);
    udp_peer_poll(1);
    right_hosts();
    CHECK_EQ(went(0x15), 1);
    CHECK_EQ(went(0x16), 1);
    CHECK_EQ(went(0x25), 1);
    return check_done("test_udp_peer");
}

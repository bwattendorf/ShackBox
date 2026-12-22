/* tci_server.c with the Wi-Fi module's host driver stood in for: a
 * client's state is the heap's only while its connection lasts (none
 * while no program is connected, the server listening or not), given
 * back when the client goes, when the server is switched off and when the
 * module stops; a client the heap has no room for is refused (its socket
 * closed, the malloc-failed hook never reached) and the next one taken
 * once there is room; a third client waits while two are connected. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../wifi/tci_server.c"

/* ------------------------------------------------------------ the radio, the web page's audio */

struct radio_state radio = { .hz = 145500000, .rx = 1, .mode = RADIO_FM, .smeter = 0x100 };
struct radio_tx_state radio_tx;
volatile int radio_want_tx, radio_tx_hold;
void radio_request(uint32_t hz, int m) { (void)hz, (void)m; }
int radio_can_tune(uint32_t hz) { return hz >= 30000 && hz <= 470000000; }
int radio_mode_ok(int m, uint32_t hz) { (void)m, (void)hz; return 1; }
int radio_smeter_db(int m) { (void)m; return 0; }
uint32_t web_audio_count(void) { return 0; }
int16_t web_audio_at(uint32_t i) { (void)i; return 0; }

/* ------------------------------------------------------------ the module */

#define LISTEN_SD 3
static int next_sd = 10, accepts_waiting, closes, closed[64];
static int recv_closed[64];             /* by socket: the client has gone */

_i16 sl_Socket(_i16 domain, _i16 type, _i16 proto)
{
    (void)domain, (void)type, (void)proto;
    return LISTEN_SD;
}

_i16 sl_Bind(_i16 sd, const SlSockAddr_t *a, _i16 len) { (void)sd, (void)a, (void)len; return 0; }
_i16 sl_Listen(_i16 sd, _i16 backlog) { (void)sd, (void)backlog; return 0; }

_i16 sl_SetSockOpt(_i16 sd, _i16 level, _i16 name, const void *val, SlSocklen_t len)
{
    (void)sd, (void)level, (void)name, (void)val, (void)len;
    return 0;
}

_i16 sl_Accept(_i16 sd, SlSockAddr_t *a, SlSocklen_t *len)
{
    (void)sd, (void)len;
    if (!accepts_waiting)
        return SL_ERROR_BSD_EAGAIN;
    accepts_waiting--;
    memset(a, 0, sizeof(SlSockAddrIn_t));
    ((SlSockAddrIn_t *)a)->sin_addr.s_addr = 0x0201A8C0;  /* 192.168.1.2 */
    return (_i16)next_sd++;
}

_i16 sl_Send(_i16 sd, const void *buf, _i16 len, _i16 flags)
{
    (void)sd, (void)buf, (void)flags;
    return len;
}

_i16 sl_Recv(_i16 sd, void *buf, _i16 len, _i16 flags)
{
    (void)buf, (void)len, (void)flags;
    return recv_closed[sd] ? 0 : SL_ERROR_BSD_EAGAIN;
}

_i16 sl_Close(_i16 sd)
{
    closes++;
    closed[sd]++;
    return 0;
}

/* sl_Select's sets: unused, as the test reads all (tci_server_reads(0)) */
void SL_SOCKET_FD_SET(_i16 sd, SlFdSet_t *s) { (void)sd, (void)s; }
_i16 SL_SOCKET_FD_ISSET(_i16 sd, SlFdSet_t *s) { (void)sd, (void)s; return 1; }

static void turn(void)
{
    tci_server_open();
    tci_server_reads(0);
    tci_server_send();
    host_rtos_ticks += 20;
}

int main(void)
{
    size_t used0 = host_heap_used, one = sizeof(struct tci_client);
    int blocks0 = host_heap_blocks;

    /* the state is the heap's: none until a client comes */
    CHECK(one > 16384);

    /* web-audit M2: with no console password set, TCI never listens, even
     * with TCI=ON, and accepts no client */
    tci_server_config(1, 0);
    turn();
    CHECK(!tci_server_listening());
    accepts_waiting = 1;
    turn();
    CHECK_EQ(tci_server_clients(), 0);
    accepts_waiting = 0;
    CHECK_EQ(host_heap_used, used0);
    /* a password appears -> it may listen; it goes away -> closed again */
    tci_server_config(1, 1);
    turn();
    CHECK(tci_server_listening());
    tci_server_config(1, 0);
    CHECK(!tci_server_listening());
    tci_server_config(0, 0);
    turn();

    tci_server_config(1, 1);
    turn();
    CHECK(tci_server_listening());
    CHECK_EQ(tci_server_clients(), 0);
    CHECK_EQ(host_heap_used, used0);

    /* one client: one state taken, back when it goes */
    accepts_waiting = 1;
    turn();
    CHECK_EQ(tci_server_clients(), 1);
    CHECK_EQ(host_heap_used, used0 + one);
    CHECK_EQ(host_heap_blocks, blocks0 + 1);
    recv_closed[10] = 1;
    turn();
    CHECK_EQ(tci_server_clients(), 0);
    CHECK_EQ(closed[10], 1);
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(host_heap_blocks, blocks0);

    /* two at once; a third waits (not accepted) until one goes */
    accepts_waiting = 3;
    turn();                             /* one accepted a turn */
    turn();
    turn();
    CHECK_EQ(tci_server_clients(), 2);
    CHECK_EQ(host_heap_used, used0 + 2 * one);
    CHECK_EQ(accepts_waiting, 1);
    CHECK_EQ(tci_server_listeners(), 0);
    recv_closed[11] = 1;
    turn();                             /* 11 goes; 13 taken on the next turn's accept */
    turn();
    CHECK_EQ(accepts_waiting, 0);
    CHECK_EQ(tci_server_clients(), 2);
    CHECK_EQ(host_heap_used, used0 + 2 * one);

    /* the module stops: its sockets gone, the states back */
    tci_server_lost();
    CHECK_EQ(tci_server_clients(), 0);
    CHECK(!tci_server_listening());
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(host_heap_blocks, blocks0);

    /* switched off with a client connected: closed, its state back */
    accepts_waiting = 1;
    turn();
    CHECK_EQ(tci_server_clients(), 1);
    CHECK_EQ(host_heap_used, used0 + one);
    closes = 0;
    tci_server_config(0, 1);
    CHECK_EQ(closes, 2);                /* the client and the server socket */
    CHECK_EQ(tci_server_clients(), 0);
    CHECK_EQ(host_heap_used, used0);
    turn();
    CHECK(!tci_server_listening());     /* off: no server */

    /* no room in the heap: the client refused, its socket closed, nothing
     * held and the malloc-failed hook not reached; taken once there is room */
    tci_server_config(1, 1);
    turn();
    host_heap_largest = one - 1;
    accepts_waiting = 1;
    int sd = next_sd;
    turn();
    CHECK_EQ(tci_server_clients(), 0);
    CHECK_EQ(closed[sd], 1);
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(host_heap_full, 0);
    host_heap_largest = (size_t)-1;
    accepts_waiting = 1;
    turn();
    CHECK_EQ(tci_server_clients(), 1);
    CHECK_EQ(host_heap_used, used0 + one);
    tci_server_stop();
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(host_heap_blocks, blocks0);
    return check_done("test_tci_server");
}

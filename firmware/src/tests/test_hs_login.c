/* app/hs_login.c: TEST in SET > Hotspot Passwords, against a stand-in for
 * a DMR master. Accepted, refused (the ID, the password), silent, no
 * network, no name; the setup, a ping or a call is never sent; the goodbye
 * is; the password goes out only as its digest and is wiped at the end. */
#include "host.h"
#include "rtos.h"
#include "lib.h"
static void *my_malloc(size_t n);
static void my_free(void *p);
#define pvPortMalloc my_malloc
#define vPortFree    my_free
#include "../app/hs_login.c"
#undef pvPortMalloc
#undef vPortFree

#define PASS "passw0rd"
#define ID   310000101u

static struct udp_peer_info info;
static udp_peer_rx_fn rx;
static char kinds[200];                 /* what was sent: a letter each */
static int is_open, opened, answer_id, answer_pass, leaked;
static void *given;
static size_t given_n;

static void *my_malloc(size_t n) { given_n = n; return given = pvPortMalloc(n); }
static void my_free(void *p)
{
    for (size_t k = 0; k + 8 <= given_n; k++)
        leaked |= !memcmp((char *)p + k, PASS, 8);
    vPortFree(p);
    given = 0;
}
int udp_peer_open_n(int k, const char *host, uint32_t ip, uint16_t port, uint16_t lp, udp_peer_rx_fn f)
{
    CHECK_EQ(k, HS_LOGIN_PEER);
    CHECK(k < UDP_PEERS);
    CHECK_STR(host, "master.example");
    CHECK_EQ((int)ip, 0);
    CHECK_EQ(port, 62031);
    CHECK_EQ(lp, 0);
    rx = f;
    is_open = 1;
    opened++;
    return 1;
}
void udp_peer_close_n(int k) { (void)k; is_open = 0; }
int udp_peer_idle_n(int k) { (void)k; return 1; }
void udp_peer_info_n(int k, struct udp_peer_info *i) { (void)k; *i = info; }
int udp_peer_send_n(int k, const void *p, int n)
{
    static const uint8_t ack[11] = "RPTACK\x0a\x7e\xd4\x98", nak[10] = "MSTNAK";
    uint8_t want[HBP_RPTK_LEN];
    size_t at = strlen(kinds);

    (void)k;
    for (int i = 0; i + 8 <= n; i++)
        leaked |= !memcmp((const char *)p + i, PASS, 8);
    kinds[at] = !memcmp(p, "RPTL", 4) ? 'L' : !memcmp(p, "RPTK", 4) ? 'K' : !memcmp(p, "RPTCL", 5) ? 'x' : '?';
    if (kinds[at] == 'L' && answer_id)
        rx(answer_id > 0 ? ack : nak, answer_id > 0 ? 10 : 6);
    if (kinds[at] == 'K') {
        hbp_rptk(want, ID, ack + 6, PASS);
        CHECK(!memcmp(p, want, sizeof want));
        if (answer_pass)
            rx(answer_pass > 0 ? ack : nak, answer_pass > 0 ? 10 : 6);
    }
    return 1;
}

static int run(int id, int pass, int net, uint32_t max_ms)
{
    uint32_t t0 = host_rtos_ticks;
    int s;

    memset(kinds, 0, sizeof kinds);
    memset(&info, 0, sizeof info);
    info.state = (enum udp_peer_state)net;
    answer_id = id;
    answer_pass = pass;
    CHECK_EQ(hs_login_start("master.example", 0, PASS, ID, "N0CALL"), HLT_RUNNING);
    while ((s = hs_login_poll()) == HLT_RUNNING && host_rtos_ticks - t0 < max_ms)
        host_rtos_ticks += 50;
    CHECK(s != HLT_RUNNING);
    for (int k = 0; k < 5; k++, host_rtos_ticks += 200)         /* the goodbye, then the socket */
        CHECK_EQ(hs_login_poll(), s);
    CHECK_EQ(is_open, 0);
    CHECK(!given);
    return s;
}

int main(void)
{
    uint8_t dmrd[HBP_DMRD_LEN] = "DMRD";

    CHECK_EQ(hs_login_poll(), HLT_IDLE);
    CHECK_EQ(opened, 0);                /* nothing by itself */

    CHECK_EQ(run(1, 1, UDPP_OPEN, 1000), HLT_OK);
    CHECK_STR(kinds, "LKxx");           /* never the setup (RPTC), a ping or a call */
    CHECK_EQ(run(1, -1, UDPP_OPEN, 1000), HLT_FAILED);
    CHECK_EQ(hs_login_why(), HLW_PASS);
    CHECK_STR(kinds, "LK");
    CHECK_EQ(run(-1, 0, UDPP_OPEN, 1000), HLT_FAILED);
    CHECK_EQ(hs_login_why(), HLW_ID);
    CHECK_EQ(run(0, 0, UDPP_OPEN, 15000), HLT_FAILED);
    CHECK_EQ(hs_login_why(), HLW_SILENT);
    CHECK_STR(kinds, "LLL");
    CHECK_EQ(run(1, 0, UDPP_OPEN, 15000), HLT_FAILED);
    CHECK_EQ(hs_login_why(), HLW_CLOSED);
    CHECK_EQ(run(1, 1, UDPP_NO_NET, 5000), HLT_FAILED);
    CHECK_EQ(hs_login_why(), HLW_WIFI);
    CHECK_STR(kinds, "");
    CHECK_EQ(run(1, 1, UDPP_NO_ADDRESS, 1000), HLT_FAILED);
    CHECK_EQ(hs_login_why(), HLW_NAME);
    CHECK_EQ(run(1, 1, UDPP_RESOLVING, 40000), HLT_FAILED);
    CHECK_EQ(hs_login_why(), HLW_SILENT);

    /* the page closed in the middle; a call's datagram is not looked at */
    info.state = UDPP_OPEN;
    answer_id = 0;
    CHECK_EQ(hs_login_start("master.example", 0, PASS, ID, "N0CALL"), HLT_RUNNING);
    hs_login_poll();
    rx(dmrd, sizeof dmrd);
    CHECK_EQ(hs_login_poll(), HLT_RUNNING);
    hs_login_stop();
    CHECK_EQ(hs_login_poll(), HLT_IDLE);
    CHECK_EQ(is_open, 0);
    CHECK(!given);
    CHECK_EQ(leaked, 0);
    return check_done("test_hs_login");
}

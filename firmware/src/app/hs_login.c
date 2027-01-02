/* TEST of a DMR master's password: see hs_login.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "hbp.h"
#include "heap_room.h"
#include "hs_login.h"
#include "lib.h"
#include "udp_peer.h"

#define WIFI_MS  3000                   /* no network for this long: said so */
#define TOTAL_MS 30000                  /* the name, and every try of the login */
#define BYE_MS   500                    /* the goodbye given this long to go */
#define IN_N     4
#define IN_MAX   16                     /* the login's answers: 14 bytes at most; a longer one is none */

static struct run {
    struct hbl l;
    uint32_t began, bye_at;             /* bye_at 0: not ended yet */
    uint8_t out[HBP_OUT_MAX];
} *t;
static int state, why;
/* from the Wi-Fi task: a ring, one writer and one reader */
static struct { uint8_t n, b[IN_MAX]; } in[IN_N];
static volatile uint32_t in_wr, in_rd;

static uint32_t now_ms(void)
{
    return (uint32_t)((uint64_t)xTaskGetTickCount() * 1000u / configTICK_RATE_HZ);
}

static void hs_login_in(const uint8_t *p, int n)
{
    uint32_t w = in_wr;

    if (n < 1 || n > IN_MAX || w - in_rd >= IN_N)
        return;
    in[w % IN_N].n = (uint8_t)n;
    memcpy(in[w % IN_N].b, p, (unsigned)n);
    __asm__ volatile("" ::: "memory");  /* its bytes before its count */
    in_wr = w + 1;
}

void hs_login_stop(void)
{
    if (!t)
        return;
    udp_peer_close_n(HS_LOGIN_PEER);
    memset(t, 0, sizeof *t);            /* the password */
    __asm__ volatile("" : : "r"(t) : "memory");
    vPortFree(t);
    t = 0;
    if (state == HLT_RUNNING)
        state = HLT_IDLE;
}

/* ended: @s and @w; the goodbye if the master knows us */
static void end(uint32_t now, int s, int w)
{
    int n = hbl_close_now(&t->l, t->out);       /* wipes the password */

    if (n > 0) {                        /* twice: a datagram may be lost */
        udp_peer_send_n(HS_LOGIN_PEER, t->out, n);
        udp_peer_send_n(HS_LOGIN_PEER, t->out, n);
    }
    t->bye_at = now | 1;
    state = s;
    why = w;
}

int hs_login_start(const char *host, uint16_t port, const char *pass, uint32_t id, const char *call)
{
    struct hbp_config cfg;

    hs_login_stop();
    state = HLT_FAILED;
    why = HLW_MEMORY;
    if (!heap_room(sizeof *t + 256) || !(t = pvPortMalloc(sizeof *t)))
        return state;
    memset(t, 0, sizeof *t);
    memset(&cfg, 0, sizeof cfg);
    format(cfg.call, sizeof cfg.call, "%s", call);
    cfg.cc = 1;
    hbl_init(&t->l);
    hbl_want(&t->l, 1, id, pass, "", &cfg);
    in_rd = in_wr;
    t->began = now_ms();
    if (!t->l.want || !udp_peer_open_n(HS_LOGIN_PEER, host, 0, port ? port : HBP_PORT, 0, hs_login_in)) {
        hs_login_stop();
        return state;
    }
    why = HLW_NONE;
    return state = HLT_RUNNING;
}

int hs_login_why(void)
{
    return why;
}

int hs_login_poll(void)
{
    struct udp_peer_info i;
    uint32_t now, v;
    struct hbp_dmrd d;
    int n;

    if (!t)
        return state;
    now = now_ms();
    if (t->bye_at) {
        if (udp_peer_idle_n(HS_LOGIN_PEER) || now - t->bye_at > BYE_MS)
            hs_login_stop();
        return state;
    }
    udp_peer_info_n(HS_LOGIN_PEER, &i);
    while (in_rd != in_wr) {
        enum hbp_kind k = hbp_parse(in[in_rd % IN_N].b, in[in_rd % IN_N].n, t->l.id, &v, &d);

        __asm__ volatile("" ::: "memory");
        in_rd = in_rd + 1;
        hbl_heard(&t->l, now, k, v);
        if (t->l.state == HBL_CONFIG) { /* the password was taken: no further */
            end(now, HLT_OK, HLW_NONE);
            return state;
        }
    }
    if (t->l.state == HBL_WAITING)
        end(now, HLT_FAILED, t->l.why == hbl_why_id ? HLW_ID : t->l.why == hbl_why_pass ? HLW_PASS :
                             t->l.why == hbl_why_silent ? HLW_SILENT : HLW_CLOSED);
    else if (i.state == UDPP_NO_ADDRESS)
        end(now, HLT_FAILED, i.no_socket ? HLW_SOCKET : HLW_NAME);
    else if (i.state == UDPP_NO_NET && now - t->began > WIFI_MS)
        end(now, HLT_FAILED, HLW_WIFI);
    else if (now - t->began > TOTAL_MS)
        end(now, HLT_FAILED, HLW_SILENT);
    else
        while ((n = hbl_step(&t->l, now, i.state == UDPP_OPEN, t->out)) > 0)
            udp_peer_send_n(HS_LOGIN_PEER, t->out, n);
    return state;
}

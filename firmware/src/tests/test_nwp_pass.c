/* The Wi-Fi module handed from program to program (wifi/nwp_pass.c,
 * nwp_note.c) on TI's own host driver, against a module played here at the
 * SPI link: it numbers its messages as the real one does (2 bits in the
 * pattern before each), so a driver that starts counting at the wrong
 * place loses the sync, as on the radio. */
#include <stdlib.h>
#include "host.h"
#include "FreeRTOS.h"
#include "log.h"
#include "pins.h"
#include "nwp.h"
#include "nwp_note.h"

struct nwp_note nwp_note_test;          /* RAM_WIFI_NOTE */
#define kept nwp_note_test
#include "../wifi/nwp_pass.c"

/* ------------------------------------------------------------ the module */

static int dead;                        /* it says nothing any more */
static int resets;                      /* NHIB went low */
static unsigned seq;                    /* the number of its next message */
static int asked;                       /* DeviceGet commands heard */
static struct { uint8_t b[96]; int n; } q[8];   /* messages waiting for the host */
static int qn;
static uint8_t out[128];                /* the message being read */
static int out_n, out_at;
static uint8_t in[64];                  /* what the host writes */
static int in_n;
static int disconnects, fatals;
static uint32_t ms_now;

static void message(uint16_t opcode, const void *body, int n)
{
    uint16_t len = (uint16_t)(n + 8);
    uint8_t *b = q[qn].b;

    memset(b, 0, sizeof q[0].b);
    memcpy(b, &opcode, 2);
    memcpy(b + 2, &len, 2);
    b[4] = 10;                          /* free buffers */
    b[6] = 1460 & 255;
    b[7] = 1460 >> 8;
    memcpy(b + 12, body, (size_t)n);
    q[qn++].n = 12 + n;
}

static void lost_the_network(void)
{
    SlWlanEventDisconnect_t d;

    memset(&d, 0, sizeof d);
    d.ReasonCode = 200;
    message(SL_OPCODE_WLAN_STA_ASYNCDISCONNECTEDRESPONSE, &d, sizeof d);
}

Fd_t nwp_if_open(char *name, unsigned long flags) { return 1; }
int nwp_if_close(Fd_t fd) { return 0; }

int nwp_if_write(Fd_t fd, unsigned char *b, int len)
{
    uint16_t op, n;

    if (dead)
        return len;
    if (len == 4 && !memcmp(b, "\x65\x87\x78\x56", 4)) {
        uint32_t pat = (N2H_SYNC_PATTERN & ~7u) | 4 | (seq & 3);

        out_n = out_at = 0;
        if (qn) {
            memcpy(out, &pat, 4);
            memcpy(out + 4, q[0].b, (size_t)q[0].n);
            out_n = 4 + q[0].n;
            memmove(q, q + 1, sizeof q[0] * (size_t)--qn);
            seq++;
        }
        return len;
    }
    if (in_n + len > (int)sizeof in)
        in_n = 0;
    memcpy(in + in_n, b, (size_t)len);
    in_n += len;
    if (in_n < 8)
        return len;
    memcpy(&op, in + 4, 2);
    memcpy(&n, in + 6, 2);
    if (in_n < 8 + n)
        return len;
    in_n = 0;
    if (op == SL_OPCODE_DEVICE_DEVICEGET) {
        struct { SlDeviceSetGet_t h; SlDeviceVersion_t v; } r;

        memset(&r, 0, sizeof r);
        r.h.DeviceSetId = SL_DEVICE_GENERAL;
        r.h.Option = SL_DEVICE_GENERAL_VERSION;
        r.h.ConfigLen = sizeof r.v;
        r.v.NwpVersion[0] = 3;
        asked++;
        message(SL_OPCODE_DEVICE_DEVICEGETRESPONSE, &r, sizeof r);
    }
    return len;
}

int nwp_if_read(Fd_t fd, unsigned char *b, int len)
{
    for (int i = 0; i < len; i++)
        b[i] = out_at < out_n ? out[out_at++] : 0xFF;
    return len;
}

/* ------------------------------------------------------------ nwp.c */

static P_EVENT_HANDLER handler;
static int masked = 1, kept_on, lost_on;
static uint32_t limit;

uint32_t nwp_ms(void) { return ms_now++; }
void nwp_enable(void) { masked = 0; }
void nwp_disable(void) { masked = 1; resets++; }
int nwp_irq_register(P_EVENT_HANDLER h, void *v) { handler = h; return 0; }
void nwp_irq_mask(void) { masked = 1; }
void nwp_irq_unmask(void) { masked = 0; }
int nwp_irq_line(void) { return qn > 0; }
void nwp_wait(uint32_t ms) { ms_now += ms; }
void nwp_limit(uint32_t ms) { limit = ms; }
void nwp_power_kept(void) { kept_on++; }
void nwp_power_lost(void) { lost_on++; }

static void irq_poll(void)
{
    if (handler && !masked && qn)
        handler(0);
}

void nwp_poll(void)
{
    irq_poll();
    _SlNonOsHandleSpawnTask();
}

int nwp_sync_wait(volatile uint32_t *obj, uint32_t ms)
{
    uint32_t t0 = ms_now;

    if (limit && ms > limit)
        ms = limit;
    while (!*obj) {
        if (ms != 0xFFFFFFFFu && ms_now - t0 >= ms)
            return -1;
        CHECK(ms_now - t0 < 1000000);
        if (ms_now - t0 >= 1000000)
            exit(1);
        irq_poll();
        tiDriverSpawnCallback();
        ms_now++;
    }
    (*obj)--;
    return 0;
}

void wifi_wlan_event(SlWlanEvent_t *e) { disconnects += e->Id == SL_WLAN_EVENT_DISCONNECT; }
void wifi_netapp_event(SlNetAppEvent_t *e) {}
void wifi_device_event(SlDeviceEvent_t *e) {}
void wifi_sock_event(SlSockEvent_t *e) {}
void wifi_fatal_event(SlDeviceFatal_t *e) { fatals++; }

/* TI library, not used (the radio build leaves its caller out) */
int sl_RegisterLibsEventHandler(void) { return 0; }
int sl_UnregisterLibsEventHandler(void) { return 0; }

/* ------------------------------------------------------------ the tests */

/* nwp_off_now's wait: how often, how long, and the pins' last order then */
static int off_waits;
static uint32_t off_waited, off_psr;

void nwp_note_test_wait(uint32_t ms)
{
    off_waits++;
    off_waited = ms;
    off_psr = PSR(2);
}

static void pins(int up)
{
    P(2) = PPR(2) = up ? NWP_RUN_PINS : 0;
    PM(2) = up ? 0 : NWP_RUN_PINS;
}

/* the next program: nothing of the driver's left */
static void new_program(void)
{
    memset(g_pCB, 0xA5, sizeof *g_pCB);
    g_pCB = 0;
    g_SlDeviceStatus = 0;
    handler = 0;
    masked = 1;
}

static int ask(void)
{
    SlDeviceVersion_t v;
    _u8 opt = SL_DEVICE_GENERAL_VERSION;
    _u16 len = sizeof v;

    memset(&v, 0, sizeof v);
    return sl_DeviceGet(SL_DEVICE_GENERAL, &opt, &len, (_u8 *)&v) >= 0 && v.NwpVersion[0] == 3;
}

/* a module running, joined, and @n messages into its count */
static void running(int n)
{
    dead = qn = in_n = 0;
    seq = 0;
    resets = fatals = disconnects = kept_on = lost_on = 0;
    pins(1);
    memset(&kept, 0, sizeof kept);
    g_SlDeviceStatus = 0;
    _SlDrvDriverCBInit();
    g_pCB->FD = 1;
    g_pCB->FlowContCB.TxPoolCnt = 10;
    nwp_irq_register((P_EVENT_HANDLER)(void *)_SlDrvRxIrqHandler, 0);
    SL_SET_DEVICE_STARTED;
    masked = 0;
    for (int i = 0; i < n; i++)
        CHECK(ask());
}

int main(void)
{
    /* wherever the count stands, the next program goes on from it: to an
     * app and back, many times; the module is never reset */
    for (int n = 0; n < 9; n++) {
        running(n);
        for (int k = 0; k < 50; k++) {
            CHECK_EQ(nwp_pass_on(), 1);
            new_program();
            CHECK_EQ(nwp_take_over(), 1);
            CHECK_EQ(kept.magic, 0);
            for (int i = 0; i < k % 4; i++)
                CHECK(ask());
        }
        CHECK_EQ(kept_on, 50);
        CHECK_EQ(resets + lost_on + fatals, 0);
        CHECK_EQ(limit, 0);
    }
    CHECK_EQ(g_pCB->FlowContCB.MinTxPayloadSize, 1460);

    /* the network lost while an app without Wi-Fi was open: read by the
     * next program, as any event */
    running(3);
    CHECK_EQ(nwp_pass_on(), 1);
    lost_the_network();
    new_program();
    CHECK_EQ(nwp_take_over(), 1);
    for (int i = 0; i < 5; i++)
        nwp_poll();
    CHECK_EQ(disconnects, 1);
    CHECK(ask());
    CHECK_EQ(fatals, 0);

    /* one on its way as this program leaves: read first, by this one */
    running(2);
    lost_the_network();
    CHECK_EQ(nwp_pass_on(), 1);
    CHECK_EQ(disconnects, 1);
    CHECK_EQ(qn, 0);
    /* and nothing more is read by it once the note is written */
    lost_the_network();
    nwp_poll();
    CHECK_EQ(qn, 1);
    new_program();
    CHECK_EQ(nwp_take_over(), 1);

    /* the count is wrong (an older app used the module and left it on): the
     * sync is lost, said in time, and the module is to be started afresh */
    running(2);
    CHECK_EQ(nwp_pass_on(), 1);
    seq++;
    new_program();
    CHECK_EQ(nwp_take_over(), 0);
    CHECK_EQ(lost_on, 1);
    CHECK_EQ(resets, 1);
    CHECK_EQ(limit, 0);
    CHECK(g_pCB == 0 && !SL_IS_DEVICE_STARTED && !SL_IS_RESTART_REQUIRED);

    /* a module that says nothing: not waited for longer than ANSWER_MS */
    running(1);
    CHECK_EQ(nwp_pass_on(), 1);
    dead = 1;
    new_program();
    {
        uint32_t t0 = ms_now;

        CHECK_EQ(nwp_take_over(), 0);
        CHECK(ms_now - t0 < 2 * ANSWER_MS);
    }
    CHECK_EQ(lost_on, 1);
    CHECK(g_pCB == 0 && !SL_IS_DEVICE_STARTED && !SL_IS_RESTART_REQUIRED);

    /* no note; a damaged one; the module off since (a power-off, an older
     * app's stop): nothing is touched */
    CHECK_EQ(nwp_take_over(), 0);
    running(1);
    CHECK_EQ(nwp_pass_on(), 1);
    kept.seq ^= 1;
    new_program();
    CHECK_EQ(nwp_take_over(), 0);
    running(1);
    CHECK_EQ(nwp_pass_on(), 1);
    pins(0);
    new_program();
    CHECK_EQ(nwp_take_over(), 0);
    CHECK_EQ(kept_on, 0);
    CHECK_EQ(kept.magic, 0);

    /* a driver stopped by an error hands nothing on; nor one kept busy */
    running(1);
    SL_SET_RESTART_REQUIRED;
    CHECK_EQ(nwp_pass_on(), 0);
    CHECK_EQ(kept.magic, 0);
    running(1);
    g_pCB->FlowContCB.TxPoolCnt = FLOW_CONT_MIN;
    CHECK_EQ(nwp_pass_on(), 0);

    /* the radio goes off in an app without Wi-Fi: the module stopped, but
     * only one that was handed on */
    running(1);
    PSR(2) = 0;
    nwp_note_drop();
    CHECK_EQ(PSR(2), 0);
    CHECK_EQ(nwp_pass_on(), 1);
    nwp_note_drop();
    CHECK_EQ(PSR(2), (uint32_t)(NWP_NHIB | NWP_NRESET) << 16);
    CHECK_EQ(kept.magic, 0);

    /* the radio goes off (#243): a module still powered is stopped whatever
     * the note says, in stock's order: NHIB and NRESET low, 200 ms, then its
     * supply; nothing is handed on */
    pins(1);
    kept.magic = 0;                             /* no note: the Wi-Fi task was cut short, say */
    PSR(2) = 0;
    PM(4) = 0;
    PMC(4) = NWP_SPI_PINS;
    off_waits = 0;
    CHECK_EQ(nwp_off_now(), 1);
    CHECK_EQ(off_waits, 1);
    CHECK_EQ(off_waited, NWP_OFF_WAIT_MS);
    CHECK_EQ(off_psr, (uint32_t)(NWP_NHIB | NWP_NRESET) << 16);   /* at the wait: off the air, still supplied */
    CHECK_EQ(PSR(2), (uint32_t)NWP_PWS << 16);                    /* after it: the supply off */
    CHECK_EQ(PMC(4) & NWP_SPI_PINS, 0);                           /* the SPI pins: plain inputs */
    CHECK_EQ(PM(4) & NWP_SPI_PINS, NWP_SPI_PINS);
    /* ... one handed on too, and its note is gone */
    running(1);
    CHECK_EQ(nwp_pass_on(), 1);
    CHECK(kept.magic != 0);
    off_waits = 0;
    CHECK_EQ(nwp_off_now(), 1);
    CHECK_EQ(off_waits, 1);
    CHECK_EQ(kept.magic, 0);
    /* one stopped as it should be (its supply off), or never started (the
     * pins still inputs): nothing done, no wait */
    pins(0);
    PSR(2) = 0;
    off_waits = 0;
    CHECK_EQ(nwp_off_now(), 0);
    CHECK_EQ(off_waits, 0);
    CHECK_EQ(PSR(2), 0);
    P(2) = PPR(2) = 0;
    PM(2) = 0;                                  /* outputs, all low: nwp_power(0)'s end */
    CHECK_EQ(nwp_off_now(), 0);
    CHECK_EQ(PSR(2), 0);

    CHECK(sizeof(struct nwp_note) <= 256);      /* board.h: 0x209C0300..0x209C03FF */
    CHECK(RAM_WIFI_NOTE + sizeof(struct nwp_note) <= 0x209C0400);
    return check_done("test_nwp_pass");
}

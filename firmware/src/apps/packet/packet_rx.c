/* PACKET receive: see packet_rx.h. */
#include "FreeRTOS.h"
#include "task.h"
#include "packet_rx.h"
#include "kit_disc.h"
#include "kit_radio.h"
#include "kit_time.h"
#include "lib.h"
#include "log.h"
#include "modes.h"
#include "shackbox_g3ruh.h"
#include "shackbox_pktmon.h"
#include "voc_cmd.h"

#undef LOG_TAG
#define LOG_TAG "packet"

#define G3RUH_RATE 24000                /* the discriminator's (LINK_RATE) */

/* the monitor model, written on the kit's discriminator task, read by the
 * gui task under a short critical section */
static struct pkt_mon mon;
static struct pkt_rx_status st;
static volatile int run;                /* the listener is set */
static volatile int baud;               /* PKT_BAUD_* in force on the task */
static volatile int want_baud;          /* asked by the gui */
static int started;                     /* the decoders have been reset once */

static uint32_t now_ms(void)
{
    return ticks() / TICKS_PER_MS;
}

/* The ftype the monitor keeps mirrors shackbox_pktmon.h's SBX_PKTMON_FT_*,
 * so an AX.25/FX.25/IL2P frame's type passes straight through. */
static uint8_t kind_of(uint8_t pktmon_kind)
{
    switch (pktmon_kind) {
    case SBX_PKTMON_FX25:
        return PKT_K_FX25;
    case SBX_PKTMON_IL2P:
        return PKT_K_IL2P;
    default:
        return PKT_K_AX25;
    }
}

/* rx_start (the kit's discriminator task): the decoders reset. */
void pkt_rx_start(void)
{
    sbx_pktmon_init();
    sbx_g3ruh_init(G3RUH_RATE);
    started = 1;
    baud = want_baud;
}

static void snapshot_counts(void)
{
    struct sbx_pktmon_counts pc;
    struct sbx_g3ruh_status gs;

    sbx_pktmon_counts(&pc);
    sbx_g3ruh_status(&gs);
    taskENTER_CRITICAL();
    st.ax25 = pc.ax25;
    st.fx25 = pc.fx25;
    st.il2p = pc.il2p;
    st.g3ruh = gs.frames;
    st.corrected = pc.corrected;
    st.dropped = pc.dropped + gs.dropped;
    st.g3ruh_dcd = gs.dcd ? 1 : 0;
    st.frames = mon.total;
    st.seq = mon.seq;
    taskEXIT_CRITICAL();
}

void pkt_rx_samples(const int16_t *x, int n)
{
    char text[PKT_TEXT + 16];
    struct sbx_pktmon_frame info;
    uint32_t t;
    int got;

    if (!started)
        pkt_rx_start();
    if (want_baud != baud)
        baud = want_baud;              /* both decoders stay primed; just route */

    st.samples += (uint32_t)(n < 0 ? 0 : n);
    t = now_ms();

    if (baud == PKT_BAUD_9600) {
        sbx_g3ruh_push(x, n);
        while ((got = sbx_g3ruh_read_tnc2(text, PKT_TEXT)) > 0) {
            taskENTER_CRITICAL();
            pkt_mon_add(&mon, PKT_K_9600, PKT_FT_NONE, 0, text, t);
            taskEXIT_CRITICAL();
        }
    } else {
        sbx_pktmon_push(x, n);
        while (sbx_pktmon_read(text, PKT_TEXT, &info) > 0) {
            taskENTER_CRITICAL();
            pkt_mon_add(&mon, kind_of(info.kind), info.ftype, info.corrected, text, t);
            taskEXIT_CRITICAL();
        }
    }
    snapshot_counts();
}

static const struct dv_listen listener = { "PACKET", pkt_rx_start, pkt_rx_samples };

int pkt_rx_want(int on)
{
    if (!on) {
        voc_link_listen(0);            /* the discriminator let go, keying allowed */
        run = 0;
        st.run = 0;
        return 0;
    }
    if (kit_disc_start()) {
        st.no_mem = 1;
        LOGE("no room for the discriminator's task");
        return -1;
    }
    started = 0;                        /* rx_start resets the decoders */
    run = 1;
    st.run = 1;
    st.no_mem = 0;
    voc_link_listen(&listener);
    return 0;
}

void pkt_rx_status(struct pkt_rx_status *s)
{
    taskENTER_CRITICAL();
    *s = st;
    s->baud = baud;
    s->lost = kit_disc_lost();
    taskEXIT_CRITICAL();
}

int pkt_rx_count(void)
{
    int c;
    taskENTER_CRITICAL();
    c = pkt_mon_count(&mon);
    taskEXIT_CRITICAL();
    return c;
}

int pkt_rx_get(int i, struct pkt_line *out)
{
    const struct pkt_line *l;
    int r = -1;

    taskENTER_CRITICAL();
    l = pkt_mon_get(&mon, i);
    if (l) {
        *out = *l;
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

int pkt_rx_sess_count(void)
{
    int c;
    taskENTER_CRITICAL();
    c = pkt_mon_sess_count(&mon);
    taskEXIT_CRITICAL();
    return c;
}

int pkt_rx_sess_get(int i, struct pkt_sess *out)
{
    const struct pkt_sess *s;
    int r = -1;

    taskENTER_CRITICAL();
    s = pkt_mon_sess_get(&mon, i);
    if (s) {
        *out = *s;
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

void pkt_rx_set_filter(const char *f)
{
    taskENTER_CRITICAL();
    pkt_mon_set_filter(&mon, f);
    taskEXIT_CRITICAL();
}

void pkt_rx_baud(int b)
{
    want_baud = (b == PKT_BAUD_9600) ? PKT_BAUD_9600 : PKT_BAUD_1200;
}

void pkt_rx_clear(void)
{
    taskENTER_CRITICAL();
    pkt_mon_clear(&mon);
    taskEXIT_CRITICAL();
}

uint32_t pkt_rx_seq(void)
{
    uint32_t s;
    taskENTER_CRITICAL();
    s = mon.seq;
    taskEXIT_CRITICAL();
    return s;
}

void pkt_rx_poll(void)
{
    uint32_t t = now_ms();
    taskENTER_CRITICAL();
    pkt_mon_age(&mon, t);
    taskEXIT_CRITICAL();
}

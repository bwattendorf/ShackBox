/* WSPR receive: see wspr_rx.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "ft8_rx.h"
#include "gps.h"
#include "heap_room.h"
#include "log.h"
#include "radio.h"
#include "settings.h"
#include "wspr_rx.h"

#undef LOG_TAG
#define LOG_TAG "wspr"

#define RATE       16000                /* the feed (radio_want_audio: 48 kHz / 3) */
#include "shackbox_marschat.h"
#include "shackbox_rxmode.h"
#include "shackbox_wsprrx.h"
/* the feed: FT8's ring of it (ft8_rx.h), the same samples, 16 s of them (a
 * slot joined 6 s late, and room); WSPR keeps no copy of its own */
#define RING_N     FT8_RX_RING_N
#define SLOT_N     ((uint32_t)RATE * (WSPR_SLOT_MS / 1000))
#define STACK      (10 * 1024)          /* words: 40 kB; the decode's largest frame is 16 kB */
#define POLL_MS    50
#define SIGNALS_N  ((uint32_t)RATE * 114)  /* a slot's signals are off the air by here */
#define MOVED_HZ   200                  /* the dial this far off is another place, not a nudge */
#define CHUNK      64                   /* 12 kHz samples to the receiver at a time */

static volatile int want;
static struct wspr_spots spots;
static struct wspr_rx_status st = { .state = WSPR_RX_OFF, .last_n = -1, .last_mc = -1, .wait_s = -1 };

void wspr_rx_audio(int16_t *out, int n)
{
    ft8_rx_audio(out, n);
}

void wspr_rx_status(struct wspr_rx_status *out)
{
    taskENTER_CRITICAL();
    *out = st;
    taskEXIT_CRITICAL();
}

uint32_t wspr_rx_seq(void)
{
    return spots.seq;
}

int wspr_rx_spot(uint32_t i, struct wspr_spot *out)
{
    int r;

    taskENTER_CRITICAL();
    r = wspr_spots_get(&spots, i, out);
    taskEXIT_CRITICAL();
    return r;
}

void wspr_rx_grid(char *g)
{
    struct settings s;
    char p[8];

    gps_grid(p);
    if (p[0]) {
        memcpy(g, p, 6);
        g[6] = 0;
        return;
    }
    settings_get(&s);
    memcpy(g, s.ft8_grid, 4);
    g[4] = 0;
}

static void set_state(enum wspr_rx_state s)
{
    taskENTER_CRITICAL();
    st.state = s;
    taskEXIT_CRITICAL();
}

static TaskHandle_t task;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* the slot's spots to the list, each with its distance from us */
static void publish(int n, uint32_t slot_s, uint32_t dial_hz)
{
    char me[8];

    wspr_rx_grid(me);
    for (int i = 0; i < n; i++) {
        struct sbx_wsprrx_spot sp;
        struct wspr_spot x;
        int deg = 0;

        if (sbx_wsprrx_spot(i, &sp))
            continue;
        memset(&x, 0, sizeof x);
        memcpy(x.call, sp.call, sizeof x.call);
        x.call[sizeof x.call - 1] = 0;
        memcpy(x.grid, sp.grid, sizeof x.grid);
        x.grid[sizeof x.grid - 1] = 0;
        x.dbm = sp.dbm;
        x.snr_db = sp.snr_db;
        x.dt_ds = sp.dt_ds;
        x.freq_dhz = sp.freq_dhz;
        x.dial_hz = dial_hz;
        x.slot_s = slot_s;
        if (!me[0] || wspr_path(me, x.grid, &x.km, &deg))
            x.km = -1;
        x.deg = (int16_t)deg;
        taskENTER_CRITICAL();
        wspr_spots_put(&spots, &x);
        taskEXIT_CRITICAL();
    }
}

/* the slot's MarsChat frames to the messages (shackbox_marschat.h); the
 * screen reads them too, so each call in a critical section (each is
 * short: a frame's fields and a copy). The frames given, kept or not. */
static int publish_mc(uint32_t slot_s)
{
    int n = sbx_wsprrx_mc_count(), given = 0;

    for (int i = 0; i < n; i++) {
        struct sbx_wsprrx_frame fr;

        if (sbx_wsprrx_mc_frame(i, &fr))
            continue;
        taskENTER_CRITICAL();
        sbx_marschat_heard(fr.bits, fr.freq_dhz, fr.snr_db, fr.dt_ds, slot_s);
        taskEXIT_CRITICAL();
        given++;
    }
    taskENTER_CRITICAL();
    sbx_marschat_slot_end(slot_s);
    taskEXIT_CRITICAL();
    return given;
}

uint32_t wspr_rx_mc_changes(void)
{
    uint32_t c;

    taskENTER_CRITICAL();
    c = sbx_marschat_changes();
    taskEXIT_CRITICAL();
    return c;
}

int wspr_rx_mc_msg(int i, struct sbx_marschat_msg *out)
{
    int r;

    taskENTER_CRITICAL();
    r = sbx_marschat_msg(i, out);
    taskEXIT_CRITICAL();
    return r;
}

int wspr_rx_mc_station(int label, struct sbx_marschat_station *out)
{
    int r = -1;

    taskENTER_CRITICAL();
    for (int i = 0; i < SBX_MARSCHAT_STATIONS && r; i++)
        if (!sbx_marschat_station(i, out) && out->label == label)
            r = 0;
    taskEXIT_CRITICAL();
    return r;
}

/* off, and still not wanted: the task ends. Its handle let go first (in
 * the critical section that reads want), so that wspr_rx_on makes a new
 * one from then on; by then the feed is off and the decoder's area let go. */
static int leave(void)
{
    int bye;

    taskENTER_CRITICAL();
    bye = !want;
    if (bye)
        task = 0;
    taskEXIT_CRITICAL();
    return bye;
}

/* the radio's dial (on its way there or there) */
static uint32_t dial_now(void)
{
    return radio_want_hz ? radio_want_hz : radio.hz;
}

static void wspr_task(void *arg)
{
    static struct wspr_rs rs;
    const int16_t *ring = ft8_rx_ring();
    int16_t out[CHUNK];
    uint32_t first = 0, r = 0, end = 0, slot_s = 0, dial = 0;
    int on = 0, listening = 0, decoded = 0, nout = 0, held = 0;

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the receiver is built hard-float (VFP, NEON) */
    taskENTER_CRITICAL();
    sbx_marschat_show_cyrillic(0);     /* the fonts have no Cyrillic: the Latin letters sent */
    taskEXIT_CRITICAL();
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        if (want != on) {
            on = want;
            listening = 0;
            decoded = 0;
            radio_audio_use(RADIO_AUDIO_WSPR, on);
            set_state(on ? WSPR_RX_WAITING : WSPR_RX_OFF);
            if (!on && held) {          /* off: the decoder's memory free for FT8 */
                sbx_rxmode_release(SBX_RXMODE_WSPR);
                held = 0;
            }
        }
        if (!on) {
            if (leave())
                break;
            continue;
        }
        if (!held) {                    /* the decoder's memory: FT8 or FT4 may still hold it */
            if (sbx_rxmode_claim(SBX_RXMODE_WSPR)) {
                set_state(WSPR_RX_BUSY);
                continue;
            }
            held = 1;
            set_state(WSPR_RX_WAITING);
        }
        if (!listening) {               /* waiting for a slot to start */
            int32_t utc = ft8_rx_utc_ms();
            int late = wspr_slot_late(utc);

            taskENTER_CRITICAL();
            st.state = utc < 0 ? WSPR_RX_NO_TIME : WSPR_RX_WAITING;
            st.wait_s = wspr_slot_wait_s(utc);
            if (decoded && late < 0 && utc >= 0) {     /* the decode ran past the next slot's join */
                st.lost++;
                decoded = 0;
            }
            taskEXIT_CRITICAL();
            if (late < 0)
                continue;
            decoded = 0;
            /* from the slot's first sample, back in the ring if joined late */
            first = r = ft8_rx_ring_w() - (uint32_t)late * (RATE / 1000u);
            end = first + SLOT_N;
            slot_s = (uint32_t)(utc - late) / 1000u;
            dial = dial_now();
            wspr_rs_reset(&rs);
            nout = 0;
            sbx_wsprrx_start();
            listening = 1;
            taskENTER_CRITICAL();
            st.state = WSPR_RX_LISTENING;
            st.slot_s = slot_s;
            st.heard_s = 0;
            taskEXIT_CRITICAL();
        }
        {
            uint32_t w = ft8_rx_ring_w(), to, d = dial_now();

            if (w - first < SIGNALS_N && (d > dial ? d - dial : dial - d) > MOVED_HZ) {
                listening = 0;          /* tuned away under the slot: its spots would be on the wrong band */
                st.moved++;
                set_state(WSPR_RX_WAITING);
                continue;
            }

            if (w - r > RING_N - RATE) {     /* the audio overran: this slot is gone */
                listening = 0;
                st.lost++;
                LOGW("slot %02lu:%02lu lost: the audio overran", (unsigned long)(slot_s / 3600),
                     (unsigned long)(slot_s / 60 % 60));
                continue;
            }
            to = (int32_t)(w - end) >= 0 ? end : w;
            while (r != to) {
                if (wspr_rs_put(&rs, ring[r++ % RING_N], &out[nout]) && ++nout == CHUNK) {
                    sbx_wsprrx_push(out, CHUNK);
                    nout = 0;
                }
            }
            st.heard_s = (r - first) / RATE;
            if (r != end)
                continue;
            if (nout)
                sbx_wsprrx_push(out, (uint32_t)nout);
            nout = 0;
        }
        /* the slot is in: decode it, then wait for (or join late) the next */
        {
            uint32_t t0 = now_ms(), took;
            int n, mc;

            set_state(WSPR_RX_DECODING);
            n = sbx_wsprrx_finish();
            took = now_ms() - t0;
            publish(n, slot_s, dial);
            mc = publish_mc(slot_s);
            taskENTER_CRITICAL();
            st.last_n = n;
            st.last_mc = mc;
            st.last_ms = took;
            st.slots++;
            st.stack_free = (uint32_t)uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t);
            taskEXIT_CRITICAL();
            LOGI("%02lu:%02lu %d spots, %d MarsChat, decoded in %lu ms, %lu bytes of stack never used",
                 (unsigned long)(slot_s / 3600), (unsigned long)(slot_s / 60 % 60), n, mc, (unsigned long)took,
                 (unsigned long)st.stack_free);
            listening = 0;
            decoded = 1;
        }
    }
    vTaskDelete(0);                     /* the stack back to the heap (the idle task frees it) */
}

int wspr_rx_wanted(void)
{
    return want;
}

/* on: the task, made if it has ended (or is ending: leave()); off: it ends */
void wspr_rx_on(int on)
{
    int make;

    taskENTER_CRITICAL();
    want = on;
    make = on && !task;
    taskEXIT_CRITICAL();
    if (make && (!heap_room(HEAP_TASK(STACK)) ||
                 xTaskCreate(wspr_task, "wspr", STACK, 0, tskIDLE_PRIORITY + 1, &task) != pdPASS)) {  /* as ft8: time-sliced */
        task = 0;
        want = 0;
        LOGE("no room for the task (%u bytes free)", (unsigned)xPortGetFreeHeapSize());
        set_state(WSPR_RX_NO_TASK);
    }
}

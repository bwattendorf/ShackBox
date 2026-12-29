/* FT8 receive: see ft8_rx.h */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "ft8_bg.h"
#include "ft8_rx.h"
#include "ft8_tx.h"
#include "gps.h"
#include "log.h"
#include "shackbox_audio.h"
#include "shackbox_ft4.h"
#include "shackbox_ft8.h"
#include "shackbox_jt65.h"
#include "shackbox_rxmode.h"
#include "radio.h"
#include "settings.h"
#include "stage_mem.h"
#include "wspr_rx.h"

#undef LOG_TAG
#define LOG_TAG "ft8"

#define RATE       16000                /* the feed (radio_want_audio: 48 kHz / 3) */
#define RING_N     FT8_RX_RING_N        /* 16 s of it: a slot's decode must take less */
/* one round (finish_fast), or as many as there is time for: ft8_decode_paced (ft8_slot.h) */
#define HURRY_N    (RATE * 13200 / 1000)  /* a contact on: the slot decoded this far in */
#define HURRY4_N   (RATE * 5800 / 1000)   /* FT4: 0.5 s + 105 x 48 ms = 5.54 s, the last tone's end */
/* JT65: decoded 52 s into the minute, contact or not (shackbox_jt65.h:
   starts up to 5.2 s late found, 1 s + 46.8 s of symbols) */
#define JT65_N     (RATE * 52)
#define JT65_LO_HZ 200                  /* the sync tone searched from here */
#define JT65_HI_HZ 2700                 /* .. to here (the library lowers it to keep every tone) */
#define STACK      (40 * 1024)          /* words: 160 kB; the decode took 64-96 kB on a PC */
#define POLL_MS    20

/* 512 kB, in the staging area's cached part (include/stage_mem.h), all
 * zero at the start (start.S), as in .bss */
static int16_t ring[RING_N] STAGE_MEM;
static volatile uint32_t ring_w;        /* samples written */
static volatile int want, want_mode;
static volatile int want_scout;         /* Scout (scout_run.h) asks for FT8 */
static int mode;                        /* the mode the task runs: FT8_M_* (the task's) */
static struct ft8_lines lines;
static struct ft8_rx_status st = { .state = FT8_RX_OFF, .last_n = -1 };
static TaskHandle_t task;
static uint32_t slot_dial;              /* the dial (USB) at the slot's start, 0 not USB */
static int for_page;                    /* the task's: 1 run for the page, 0 FT8 in background */
static int for_scout;                   /* the task's: 1 run for Scout (for_page 0) */
static volatile int bg_on;              /* FT8 in background running (ft8_rx_background) */

/* the page's decodes, in the contact's mode (the last contact's): the
   sequencer's to hear, its turns ours */
static int contact(void)
{
    return for_page && ft8_tx_mode() == mode;
}

/* the work area's name for @m */
static int rxmode_of(int m)
{
    return m == FT8_M_FT4 ? SBX_RXMODE_FT4 : m == FT8_M_JT65 ? SBX_RXMODE_JT65 : SBX_RXMODE_FT8;
}

/* the dial now in USB (the one asked for, else the radio's), 0 in any other mode */
static uint32_t usb_dial(void)
{
    if (radio.mode != RADIO_USB)
        return 0;
    return radio_want_hz ? radio_want_hz : radio.hz;
}

void ft8_rx_sample(int16_t s)
{
    ring[ring_w % RING_N] = s;
    __asm__ volatile("" ::: "memory");  /* the sample in place before the count */
    ring_w++;
}

void ft8_rx_on(int on)
{
    want = on;
}

void ft8_rx_scout(int on)
{
    want_scout = !!on;
}

void ft8_rx_set_ft4(int on)
{
    want_mode = on ? FT8_M_FT4 : FT8_M_FT8;
}

int ft8_rx_ft4(void)
{
    return want_mode == FT8_M_FT4;
}

void ft8_rx_set_mode(int m)
{
    want_mode = m == FT8_M_FT4 || m == FT8_M_JT65 ? m : FT8_M_FT8;
}

int ft8_rx_mode(void)
{
    return want_mode;
}

static void push12k(const int16_t *x, int n)
{
    if (mode == FT8_M_FT4)
        sbx_ft4_push(x, (uint32_t)n);
    else if (mode == FT8_M_JT65)
        sbx_jt65_push(x, (uint32_t)n);
    else
        sbx_ft8_push(x, (uint32_t)n);
}

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

int32_t ft8_rx_utc_ms(void)
{
    int hh, mm, ss;
    uint32_t at;

    if (!gps.on || !gps.time_ok)
        return -1;
    do {                                /* the GPS task writes them: a steady copy */
        at = gps.rmc_ms;
        hh = gps.hh, mm = gps.mm, ss = gps.ss;
    } while (at != gps.rmc_ms);
    return ft8_utc_ms(hh, mm, ss, at, now_ms());
}

/* what the task runs now: 1 on, the mode into *@run_mode (FT8_M_*); off 0.
 * For the page while it is open (ft8_rx_on), else Scout (ft8_rx_scout),
 * else FT8 in background's (ft8_bg.h), which for_page and for_scout say.
 * JT65 only for the page. */
static int want_now(int *run_mode)
{
    static struct ft8_bg_sql sql;
    struct ft8_bg_in in;
    struct settings s;
    int page = want, scout = want_scout, page_mode = want_mode, run_ft4 = 0, on;

    settings_get(&s);
    in.setting = s.ft8_bg;
    in.page = page || scout;                /* Scout has the receiver: no background */
    in.usb = radio.mode == RADIO_USB;
    in.dial_hz = usb_dial();
    in.sql_shut = ft8_bg_sql(&sql, radio.squelch_open, now_ms());
    in.other_on = wspr_rx_wanted();
    in.owner = sbx_rxmode_owner();
    for_page = page;
    for_scout = !page && scout;
    if (page && page_mode == FT8_M_JT65) {     /* the page's alone: no background or Scout in JT65 */
        *run_mode = FT8_M_JT65;
        return 1;
    }
    on = ft8_bg_want_scout(page, page_mode == FT8_M_FT4, scout, ft8_bg_mode(&in), &run_ft4);
    *run_mode = run_ft4 ? FT8_M_FT4 : FT8_M_FT8;
    return on;
}

static void set_state(enum ft8_rx_state s)
{
    taskENTER_CRITICAL();
    st.state = s;
    taskEXIT_CRITICAL();
}

/* the slot's decodes @from.. @n - 1 to the list */
static void publish(int from, int n, uint32_t slot_s)
{
    uint32_t dial = usb_dial() == slot_dial ? slot_dial : 0;    /* moved during the slot: not known */

    for (int i = from; i < n; i++) {
        struct sbx_ft8_spot sp;
        struct ft8_line l;

        if (mode == FT8_M_JT65) {       /* JT65's: its own record, the same fields */
            struct sbx_jt65_decode d;

            if (sbx_jt65_decode(i, &d))
                continue;
            memcpy(l.text, d.text, sizeof d.text);
            l.text[sizeof d.text - 1] = 0;
            l.snr_db = d.snr_db;
            l.hz = (uint16_t)(d.freq_dhz < 0 ? 0 : d.freq_dhz / 10);   /* the sync tone, the lowest */
        } else {
            if (mode == FT8_M_FT4 ? sbx_ft4_spot(i, &sp) : sbx_ft8_spot(i, &sp))
                continue;
            memcpy(l.text, sp.text, FT8_TEXT);
            l.text[FT8_TEXT - 1] = 0;
            l.snr_db = sp.snr_db;
            l.hz = (uint16_t)(sp.freq_dhz / 10);
        }
        l.slot_s = slot_s;
        l.mode = (uint8_t)mode;
        l.dial_hz = dial;
        taskENTER_CRITICAL();
        ft8_lines_put(&lines, &l);
        taskEXIT_CRITICAL();
        if (contact())              /* the contact's sequencer hears it too (its mode, the page's) */
            ft8_tx_heard(l.text, l.snr_db);
    }
}

static int slot_ms(void)
{
    return ft8_mode_slot_ms(mode);
}

static uint32_t slot_n(void)
{
    return (uint32_t)RATE / 1000u * (uint32_t)slot_ms();
}

/* a new slot from sample @first, starting @slot_t (UTC ms of the day):
 * what it is, and the receiver ready */
static void slot_begin(uint32_t first, uint32_t slot_t, int *ours, uint32_t *end)
{
    uint32_t slot_s = slot_t / 1000u;

    /* our own transmission: nothing to hear. Background and scout are
     * receive only. */
    *ours = contact() && ft8_tx_ours(slot_s);
    slot_dial = usb_dial();
    /* a contact on: decoded at 13.2 s (the last tones end by 13.14 s;
     * FT4 5.8 s, 5.54 s), in one round, so the answer is ready for the
     * next slot's start; JT65 at 52 s, always */
    if (mode == FT8_M_JT65)
        *end = first + JT65_N;
    else
        *end = first + (contact() && ft8_tx_hurry() ? (mode == FT8_M_FT4 ? HURRY4_N : HURRY_N) : slot_n());
    if (mode == FT8_M_FT4)
        sbx_ft4_start();
    else if (mode == FT8_M_JT65)
        sbx_jt65_start(SBX_JT65_A, JT65_LO_HZ, JT65_HI_HZ);
    else
        sbx_ft8_start();
    taskENTER_CRITICAL();
    st.state = FT8_RX_LISTENING;
    st.slot_s = slot_s;
    taskEXIT_CRITICAL();
}

/* the decode running: when it began, how long it may take, its slot, and
 * how many of its messages are in the list already */
static struct {
    uint32_t t0, slot_s;
    int ms, shown;
    int until;                          /* ft8_decode_paced's */
    int drift;                          /* ft8_slot_steer's */
} dec;

/* The slot after the one from @slot_t: its first sample, counted, put right
 * by the clock (ft8_slot_steer), if the ring still has it all. */
static uint32_t next_first(uint32_t counted, uint32_t slot_t)
{
    uint32_t w = ring_w, first;
    int32_t over = ft8_slot_over(ft8_rx_utc_ms(), slot_t, slot_ms());

    if (over < 0 || over >= slot_ms()) {    /* no clock, or too long ago to say */
        dec.drift = 0;
        return counted;
    }
    first = ft8_slot_steer(counted, ft8_slot_first(w, over, RATE), RATE, &dec.drift);
    return (int32_t)(w - first) >= 0 && w - first < RING_N - RATE ? first : counted;
}

/* new messages to the list and the page as they are found */
static void dec_show(int n)
{
    if (n <= dec.shown)
        return;
    publish(dec.shown, n, dec.slot_s);
    dec.shown = n;
    st.last_n = n;
}

/* the decoder's, as it works: 1 go on, 0 time is up */
static int dec_go_on(int n)
{
    dec_show(n);
    return now_ms() - dec.t0 < (uint32_t)dec.ms;
}

static void ft8_task(void *arg)
{
    uint32_t first = 0, r = 0, end = 0, slot_t = 0;
    int on = 0, listening = 0, ours = 0, held = 0, run_mode = FT8_M_FT8;

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the decoder is built hard-float (VFP, NEON) */
    sbx_audio_set_rate(RATE);
    if (sbx_audio_add(12000, push12k) < 0)
        LOGE("no 16 to 12 kHz conversion");
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        ft8_tx_work();                  /* CQ, answer, stop: the sequencer is this task's */
        {
            int w = want_now(&run_mode);

            if (w != on || (held && run_mode != mode)) {
                on = w;
                listening = 0;
                radio_audio_use(RADIO_AUDIO_FT8, on);
                set_state(on ? FT8_RX_WAITING : FT8_RX_OFF);
                if (held) {             /* off, or the other mode: the decoder's memory let go */
                    sbx_rxmode_release(rxmode_of(mode));
                    held = 0;
                }
            }
            bg_on = w && !for_page && !for_scout;     /* after letting go: WSPR's page says why it waits */
        }
        if (!on)
            continue;
        if (!held) {                    /* the decoder's memory: WSPR may still hold it */
            int m = run_mode;

            if (sbx_rxmode_claim(rxmode_of(m))) {
                set_state(FT8_RX_BUSY);
                continue;
            }
            held = 1;
            if (m != mode) {            /* the other mode's count is not this one's */
                taskENTER_CRITICAL();
                st.last_n = -1;
                st.last_ms = 0;
                taskEXIT_CRITICAL();
            }
            mode = m;
            taskENTER_CRITICAL();
            st.mode = mode;
            taskEXIT_CRITICAL();
            set_state(FT8_RX_WAITING);
        }
        if (!listening) {               /* waiting for a slot to start */
            int32_t utc = ft8_rx_utc_ms();
            int late = ft8_slot_late_in(utc, slot_ms());

            set_state(utc < 0 ? FT8_RX_NO_TIME : FT8_RX_WAITING);
            if (late < 0)
                continue;
            first = r = ft8_slot_first(ring_w, late, RATE);
            slot_t = (uint32_t)(utc - late);
            listening = 1;
            dec.until = 0;
            dec.drift = 0;
            slot_begin(first, slot_t, &ours, &end);
        }
        {
            uint32_t w = ring_w, to;

            if (w - r > RING_N - RATE) {     /* the audio overran: this slot is gone */
                uint32_t slot_s = slot_t / 1000u;

                listening = 0;
                st.lost++;
                LOGW("slot %02lu:%02lu:%02lu lost: the decode was too slow", (unsigned long)(slot_s / 3600),
                     (unsigned long)(slot_s / 60 % 60), (unsigned long)(slot_s % 60));
                continue;
            }
            if (ours) {                 /* ours: past it, unheard; its end by the clock (ft8_slot.h) */
                int32_t utc = ft8_rx_utc_ms(), over = ft8_slot_over(utc, slot_t, slot_ms());

                if (utc < 0 ? (int32_t)(w - (first + slot_n())) < 0 : over < 0) {
                    r = w;              /* nothing fed, nothing behind: JT65's minute outlasts the ring */
                    continue;
                }
                if (over > FT8_LATE_MS) {       /* the clock set forward: join the next slot afresh */
                    listening = 0;
                    continue;
                }
                first = r = utc < 0 ? first + slot_n() : ft8_slot_first(ring_w, over, RATE);
                slot_t = ft8_slot_next(slot_t, slot_ms());
                slot_begin(first, slot_t, &ours, &end);
                continue;
            }
            to = (int32_t)(w - end) >= 0 ? end : w;
            while (r != to)
                sbx_audio_feed(ring[r++ % RING_N]);
            if (r != end)
                continue;
        }
        /* the slot is in: decode it, then straight on with the next, from
         * its first sample (the audio meanwhile kept in the ring) */
        {
            uint32_t t0 = now_ms(), took, slot_s = slot_t / 1000u;
            int n, fast = contact() && ft8_tx_hurry();
            int32_t behind = (int32_t)(ring_w - end) / (RATE / 1000);
            int32_t late = ft8_slot_over(ft8_rx_utc_ms(), slot_t, slot_ms());      /* by the clock; -1 early */

            set_state(FT8_RX_DECODING);
            /* All rounds took 14 s a slot on the radio at the idle task's
             * priority, 7.3 s one level up [HW, 2026-12-15], 20 s on a busy
             * band: one round when a contact waits, else the rounds there is
             * time for, the messages shown as they come. FT4's round cost
             * 0.4-0.5 of FT8's on a PC (shackbox-modes); not measured here. */
            dec.t0 = t0;
            dec.slot_s = slot_s;
            dec.ms = ft8_decode_paced(slot_ms(), behind, &dec.until);
            dec.shown = 0;
            if (mode == FT8_M_FT4)
                n = fast ? sbx_ft4_finish_fast() : sbx_ft4_finish_while(dec_go_on);
            else if (mode == FT8_M_JT65)
                n = sbx_jt65_finish();     /* one way only; NOT timed on the ARM yet */
            else
                n = fast ? sbx_ft8_finish_fast() : sbx_ft8_finish_while(dec_go_on);
            took = now_ms() - t0;
            dec_show(n);                /* what the decoder did not tell of by itself */
            taskENTER_CRITICAL();
            st.last_n = n;
            st.last_ms = took;
            st.slots++;
            st.stack_free = (uint32_t)uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t);
            taskEXIT_CRITICAL();
            LOGI("%s%s %02lu:%02lu:%02lu %d decoded in %lu ms (%s), begun %d ms late, %d of audio waiting, %lu bytes of stack never used",
                 mode == FT8_M_FT4 ? "FT4" : mode == FT8_M_JT65 ? "JT65" : "FT8", for_page ? "" : for_scout ? " (scout)" : " (background)", (unsigned long)(slot_s / 3600),
                 (unsigned long)(slot_s / 60 % 60), (unsigned long)(slot_s % 60), n, (unsigned long)took, fast ? "one round" : mode != FT8_M_JT65 && took >= (uint32_t)dec.ms ? "to the time limit" : "all rounds",
                 (int)(late > 0 ? late : 0), (int)behind, (unsigned long)st.stack_free);
            ft8_tx_work();
            if (contact())
                ft8_tx_heard_done(slot_s);
            first = r = next_first(first + slot_n(), slot_t);
            slot_t = ft8_slot_next(slot_t, slot_ms());
            if (!want_now(&run_mode) || run_mode != mode)
                continue;               /* the round's start lets it go */
            slot_begin(first, slot_t, &ours, &end);
        }
    }
}

void ft8_rx_init(void)
{
    if (!task)
        xTaskCreate(ft8_task, "ft8", STACK, 0, tskIDLE_PRIORITY + 1, &task);  /* as remote, dsp, wifi: time-sliced */
}

void ft8_rx_status(struct ft8_rx_status *out)
{
    taskENTER_CRITICAL();
    *out = st;
    taskEXIT_CRITICAL();
}

void ft8_rx_audio(int16_t *out, int n)
{
    uint32_t w = ring_w;

    for (int i = 0; i < n; i++)
        out[i] = ring[(w - (uint32_t)n + (uint32_t)i) % RING_N];
}

uint32_t ft8_rx_ring_w(void)
{
    return ring_w;
}

const int16_t *ft8_rx_ring(void)
{
    return ring;
}

int ft8_rx_background(void)
{
    return bg_on;
}

uint32_t ft8_rx_seq(void)
{
    return lines.seq;
}

int ft8_rx_line(uint32_t i, struct ft8_line *out)
{
    int r;

    taskENTER_CRITICAL();
    r = ft8_lines_get(&lines, i, out);
    taskEXIT_CRITICAL();
    return r;
}

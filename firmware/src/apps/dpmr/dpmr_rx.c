/* dPMR receive: see dpmr_rx.h */
#include "FreeRTOS.h"
#include "task.h"
#include "dpmr_rx.h"
#include "gps.h"
#include "lib.h"
#include "log.h"
#include "modes.h"
#include "recfile.h"
#include "voc_cmd.h"

#undef LOG_TAG
#define LOG_TAG "dpmr"

/* shared between the vocoders' task and the page: under the critical section */
static struct dpmr_call calls[DPMR_CALLS];      /* a ring: calls[at] the newest */
static int at = -1, kept;
static struct dpmr_rx_status st = { .voice_on = 1, .cc_heard = -1 };
static int invert_on;                   /* the vocoders' task's: as the decoder has it */

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

int dpmr_voice_mode(int m)
{
    return m == 0 || m == 1;
}

uint32_t dpmr446_hz(int ch)
{
    return ch >= 1 && ch <= DPMR446_CHANS ? DPMR446_HZ + (uint32_t)(ch - 1) * DPMR446_STEP : 0;
}

/* the open call, 0 none (under the critical section) */
static struct dpmr_call *open_call(void)
{
    return at >= 0 && calls[at].how == DPMR_OPEN ? &calls[at] : 0;
}

static void close_call(int how)
{
    struct dpmr_call *c = open_call();

    if (c) {
        c->how = (uint8_t)how;
        st.seq++;
    }
}

static struct dpmr_call *new_call(uint32_t now)
{
    struct dpmr_call *c;

    close_call(DPMR_QUIET);
    at = (at + 1) % DPMR_CALLS;
    if (kept < DPMR_CALLS)
        kept++;
    c = &calls[at];
    memset(c, 0, sizeof *c);
    c->first_ms = c->last_ms = now;
    c->cc = -1;
    c->how = DPMR_OPEN;
    if (gps.time_ok && gps.year >= 2020 && gps.year < 2100) {
        c->date = rec_fat_date(gps.year, gps.month, gps.day);
        c->hh = (uint8_t)gps.hh;
        c->mm = (uint8_t)gps.mm;
        c->ss = (uint8_t)gps.ss;
    }
    st.n = kept;
    st.seq++;
    return c;
}

/* an event in (the vocoders' task); 1 if its TCH blocks are voice to play */
static int take(const struct sbx_dpmr_event *e, uint32_t now)
{
    struct dpmr_call *c;
    int play = 0;

    taskENTER_CRITICAL();
    c = open_call();
    if (e->cc >= 0 && e->cc < 64)
        st.cc_heard = e->cc;
    switch (e->kind) {
    case SBX_DPMR_HEADER:
        if (!c || c->called != (e->called & 0xFFFFFF) || c->calling != (e->calling & 0xFFFFFF) ||
            now - c->last_ms > DPMR_SAME_MS)
            c = new_call(now);
        c->called = e->called & 0xFFFFFF;
        c->calling = e->calling & 0xFFFFFF;
        c->mode = (uint8_t)(e->mode & 7);
        c->packet = e->header_kind == 1;
        c->voice = !c->packet && dpmr_voice_mode(e->mode);
        c->emergency |= e->emergency != 0;
        if (e->cc >= 0 && e->cc < 64)
            c->cc = (int8_t)e->cc;
        c->last_ms = now;
        break;
    case SBX_DPMR_FRAME:
        if (!c)                         /* late entry: no header heard */
            c = new_call(now);
        c->frames++;
        c->last_ms = now;
        if (!e->crc_ok) {
            c->bad++;
        } else {
            c->mode = (uint8_t)(e->mode & 7);
            c->voice = !c->packet && dpmr_voice_mode(e->mode);
            c->emergency |= e->emergency != 0;
            if (e->cc >= 0 && e->cc < 64)
                c->cc = (int8_t)e->cc;
        }
        play = c->voice && st.voice_on;
        break;
    case SBX_DPMR_IDS:
        if (!c)
            c = new_call(now);
        c->called = e->called & 0xFFFFFF;
        c->calling = e->calling & 0xFFFFFF;
        c->last_ms = now;
        break;
    case SBX_DPMR_END:
        close_call(DPMR_ENDED);
        break;
    case SBX_DPMR_LOST:
        close_call(DPMR_LOST);
        break;
    default:
        break;
    }
    st.seq++;
    taskEXIT_CRITICAL();
    return play;
}

static void lis_start(void)
{
    sbx_dpmr_init();
    taskENTER_CRITICAL();
    invert_on = st.invert;
    taskEXIT_CRITICAL();
    sbx_dpmr_set_invert(invert_on);
}

void dpmr_rx_samples(const int16_t *x, int n)
{
    struct sbx_dpmr_event e;
    struct sbx_dpmr_counts k;
    uint32_t now = now_ms();
    int inv, played = 0;

    taskENTER_CRITICAL();
    inv = st.invert;
    taskEXIT_CRITICAL();
    if (inv != invert_on) {
        invert_on = inv;
        sbx_dpmr_set_invert(inv);
    }
    sbx_dpmr_push(x, n);
    while (sbx_dpmr_read(&e) == 1) {
        if (take(&e, now) && dv_voice) {
            for (int b = 0; b < 4; b++)
                dv_voice(1, e.tch[b], 9);       /* AMBE+2, as DMR's (untested for dPMR) */
            played += 4;
        }
        if (e.kind == SBX_DPMR_HEADER)
            LOGI("header: %lu > %lu CC %ld M %ld", (unsigned long)(e.calling & 0xFFFFFF),
                 (unsigned long)(e.called & 0xFFFFFF), (long)e.cc, (long)e.mode);
    }
    sbx_dpmr_counts(&k);
    taskENTER_CRITICAL();
    {
        struct dpmr_call *c = open_call();

        if (c && now - c->last_ms > DPMR_IDLE_MS)
            close_call(DPMR_QUIET);
    }
    st.counts = k;
    st.samples += (uint32_t)n;
    st.voice_frames += (uint32_t)played;
    taskEXIT_CRITICAL();
}

static const struct dv_listen listener = { "dPMR", lis_start, dpmr_rx_samples };

int dpmr_rx_want(int on)
{
    voc_link_listen(on ? &listener : 0);        /* set: every keying refused; 0: allowed again */
    taskENTER_CRITICAL();
    if (!on)
        close_call(DPMR_QUIET);
    st.on = on != 0;
    st.seq++;
    taskEXIT_CRITICAL();
    return 0;                           /* no heap to ask for: never refused */
}

void dpmr_rx_status(struct dpmr_rx_status *s)
{
    taskENTER_CRITICAL();
    *s = st;
    taskEXIT_CRITICAL();
}

int dpmr_rx_get(int i, struct dpmr_call *c)
{
    int r = -1;

    taskENTER_CRITICAL();
    if (i >= 0 && i < kept) {
        *c = calls[(at - i + DPMR_CALLS) % DPMR_CALLS];
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

void dpmr_rx_voice(int on)
{
    taskENTER_CRITICAL();
    st.voice_on = on != 0;
    st.seq++;
    taskEXIT_CRITICAL();
}

void dpmr_rx_invert(int on)
{
    taskENTER_CRITICAL();
    st.invert = on != 0;
    st.seq++;
    taskEXIT_CRITICAL();
}

void dpmr_rx_clear(void)
{
    taskENTER_CRITICAL();
    at = -1;
    kept = 0;
    st.n = 0;
    st.seq++;
    taskEXIT_CRITICAL();
}

void dpmr_row(char *out, int cap, const struct dpmr_call *c)
{
    static const char *const how[] = { "", "END", "LOST", "--" };
    char t[12], from[10], to[10], cc[4];

    if (c->date)
        format(t, sizeof t, "%02u:%02u:%02u", c->hh, c->mm, c->ss);
    else
        format(t, sizeof t, "%s", "--:--:--");
    if (c->calling)
        format(from, sizeof from, "%lu", (unsigned long)c->calling);
    else
        format(from, sizeof from, "%s", "?");
    if (c->called)
        format(to, sizeof to, "%lu", (unsigned long)c->called);
    else
        format(to, sizeof to, "%s", "?");
    if (c->cc >= 0)
        format(cc, sizeof cc, "%d", c->cc);
    else
        format(cc, sizeof cc, "%s", "--");
    format(out, cap, "%s %s > %s CC %s %s %u %s%s", t, from, to, cc, c->packet ? "PACKET" : c->voice ? "VOICE" : "DATA",
           (unsigned)c->frames, how[c->how < 4 ? c->how : 3], c->emergency ? " EMERG" : "");
}

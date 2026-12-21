/* PSKReporter spots on the radio: see pskrep.h. main.c's dsp task (it has
 * the VFP shackbox-modes is built for), once a second: the settings and
 * the network into pskrep_step, the decodes since the last look into the
 * library, a datagram due into the Wi-Fi task's sender (wifi/udp_psk.h). */
#define LOG_TAG "pskrep"
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "gps.h"
#include "settings.h"
#include "timeset.h"
#include "hc_feed.h"
#include "ft8_rx.h"
#include "wspr_rx.h"
#include "heap_room.h"
#include "pskrep.h"
#include "shackbox_pskreport.h"
#include "../wifi/wifi.h"
#include "../wifi/udp_psk.h"

#if PSKREP_BUILD
static struct pskrep rep;
static int started;
/* for the console (another task): taken each second here, never the
 * library's own state read from there */
static volatile struct {
    int active, due;
    char call[13], grid[5];
    uint32_t no_room, accepted, queued, duplicates, dropped, made;
} seen;
static uint32_t last_s = 0xFFFFFFFFu, ft8_seen, wspr_seen, opened_seen;

/* the library's state, lent from the heap while reporting is active
 * (pskrep.h): asked with heap_room first, so a full heap only says no */
static void *lend(uint32_t n)
{
    return heap_room(n) ? pvPortMalloc(n) : 0;
}

static void give_back(void *m)
{
    vPortFree(m);
}

/* the GPS's UTC, Unix seconds; 0 not known */
static uint32_t utc_now(uint32_t now_ms)
{
    uint32_t at, t;
    int y, mo, d, hh, mm, ss;

    if (!timeset_ok(&gps, now_ms))
        return 0;
    do {
        at = gps.rmc_ms;
        y = gps.year, mo = gps.month, d = gps.day;
        hh = gps.hh, mm = gps.mm, ss = gps.ss;
    } while (at != gps.rmc_ms);
    t = hc_unix(y, mo, d, hh, mm, ss);
    return t ? t + (now_ms - at) / 1000u : 0;
}

/* the decodes since the last look, into the library (pskrep_ft8 and
 * pskrep_wspr take none while it is not active) */
static void decodes(uint32_t mono_s, uint32_t unix_s)
{
    uint32_t seq = ft8_rx_seq();

    if (seq - ft8_seen > FT8_LINES)
        ft8_seen = seq - FT8_LINES;
    for (; ft8_seen != seq; ft8_seen++) {
        struct ft8_line l;

        if (!ft8_rx_line(ft8_seen, &l))
            (void)pskrep_ft8(&rep, &l, mono_s, unix_s);
    }
    seq = wspr_rx_seq();
    if (seq - wspr_seen > WSPR_SPOTS)
        wspr_seen = seq - WSPR_SPOTS;
    for (; wspr_seen != seq; wspr_seen++) {
        struct wspr_spot w;

        if (!wspr_rx_spot(wspr_seen, &w))
            (void)pskrep_wspr(&rep, &w, mono_s, unix_s);
    }
}

void pskrep_poll(uint32_t now_ms, const struct settings *s)
{
    uint32_t mono_s = now_ms / 1000u, unix_s, opened;
    struct pskrep_in in;
    char call[sizeof s->ft8_call + 1], grid[8];
    uint8_t *out;
    int n;

    if (mono_s == last_s)
        return;
    last_s = mono_s;
    unix_s = utc_now(now_ms);
    if (!started) {
        pskrep_init(&rep, (uint32_t)xTaskGetTickCount() * 2654435761u ^ unix_s ^ gps.rmc_ms, lend, give_back);
        ft8_seen = ft8_rx_seq();        /* from now: nothing heard before it started */
        wspr_seen = wspr_rx_seq();
        started = 1;
    }
    memcpy(call, s->ft8_call, sizeof s->ft8_call);
    call[sizeof s->ft8_call] = 0;
    wspr_rx_grid(grid);                 /* the GPS's, else the settings' (cut to 4 in pskrep_step) */
    in.on = pskrep_on_of(s->pskrep);
    in.call = call;
    in.grid = grid;
    in.mono_s = mono_s;
    in.unix_s = unix_s;
    udp_psk_want(in.on && call[0] && grid[0]);
    opened = udp_psk_opened();
    if (opened != opened_seen) {        /* a new socket: the formats again */
        opened_seen = opened;
        pskrep_new_socket(&rep);
    }
    out = udp_psk_claim();              /* 0: no network, or the last one not sent yet */
    in.wifi = out != 0 && wifi_address(0) != 0;
    decodes(mono_s, unix_s);
    n = pskrep_step(&rep, &in, out, out ? UDP_PSK_MAX : 0);
    if (out)
        udp_psk_commit(n);
    {
        sbx_psk_rep_stats_t st;
        int ok = rep.active && !sbx_psk_rep_stats_in(rep.work, &st);

        taskENTER_CRITICAL();
        seen.active = ok;
        seen.due = ok ? sbx_psk_rep_due_in_in(rep.work, mono_s) : -1;
        seen.no_room = rep.no_room;
        memcpy((char *)seen.call, rep.call, sizeof seen.call);
        memcpy((char *)seen.grid, rep.grid, sizeof seen.grid);
        seen.accepted = ok ? st.accepted : 0;
        seen.queued = ok ? st.queued : 0;
        seen.duplicates = ok ? st.duplicates : 0;
        seen.dropped = ok ? st.dropped_full + st.dropped_old : 0;
        seen.made = rep.datagrams;
        taskEXIT_CRITICAL();
    }
}

void pskrep_info(void)
{
    struct udp_psk_info u;
    char call[13], grid[5];
    int active, due;
    uint32_t no_room, accepted, queued, duplicates, dropped, made;

    udp_psk_info(&u);
    taskENTER_CRITICAL();
    active = seen.active;
    due = seen.due;
    memcpy(call, (const char *)seen.call, sizeof call);
    memcpy(grid, (const char *)seen.grid, sizeof grid);
    accepted = seen.accepted, queued = seen.queued, duplicates = seen.duplicates, dropped = seen.dropped;
    made = seen.made;
    no_room = seen.no_room;
    taskEXIT_CRITICAL();
    if (!active) {
        say("pskrep: off (SET > Function > PSKReporter ON, a call and a locator needed); %lu datagrams sent; "
            "%lu starts without the %lu bytes it borrows\n",
            (unsigned long)u.sent, (unsigned long)no_room, (unsigned long)pskrep_work_bytes());
        return;
    }
    say("pskrep: %s %s, socket %s, next report in %d s; spots %lu taken, %lu waiting, %lu repeats, %lu dropped; "
        "%lu datagrams made, %lu sent, %lu refused\n",
        call, grid, u.open ? "open" : "closed (no Wi-Fi yet)", due, (unsigned long)accepted, (unsigned long)queued,
        (unsigned long)duplicates, (unsigned long)dropped, (unsigned long)made, (unsigned long)u.sent,
        (unsigned long)u.failed);
}

#else /* !PSKREP_BUILD: see pskrep.h */

void pskrep_poll(uint32_t now_ms, const struct settings *s)
{
    (void)now_ms;
    (void)s;
}

void pskrep_info(void)
{
    say("pskrep: not in this build (PSKREP_BUILD 0, app/pskrep.h: the RAM it needs is not free yet)\n");
}

#endif

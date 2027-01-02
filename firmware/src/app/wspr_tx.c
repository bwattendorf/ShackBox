/* WSPR transmit: see wspr_tx.h */
#include "FreeRTOS.h"
#include "task.h"
#include "ft8_rx.h"
#include "gen_tx.h"
#include "gps.h"
#include "lib.h"
#include "log.h"
#include "modes.h"
#include "radio.h"
#include "settings.h"
#include "shackbox_wspr.h"
#include "tx_guard.h"
#include "wspr_tx.h"

#undef LOG_TAG
#define LOG_TAG "wspr"

#define NOTE_MS 15000                   /* a note shown this long */

static struct {
    uint8_t waiting, sending;
    volatile uint8_t bad;               /* the voc task: the transmitter refused the message */
    int dbm;
    int every;                          /* minutes from a start to the next; 0 once */
    int32_t due;                        /* the next one's even minute, UTC ms of the day; -1 the next there is */
    uint32_t hz;                        /* where the press was: tuned away, it ends */
    int mode;
    char call[12], grid[5];
    char note[56];
    TickType_t note_at;
} w;

/* the voc task, once keyed: the message (checked by wspr_tx_message_ok
   at the press) and the offset loaded, the symbols started. The library
   is built hard-float: the gui task, which has no VFP, never calls it.
   A message it refuses anyway leaves nothing to send: it ends at once */
static void start(void)
{
    w.bad = sbx_wspr_set_message(w.call, w.grid, w.dbm) != 0;
    if (w.bad)
        return;
    sbx_wspr_set_offset_hz(WSPR_TX_HZ_DEF);
    sbx_wspr_tx_start();
}

static int freq(int16_t mic, int16_t *out)
{
    if (w.bad) {
        for (int k = 0; k < LINK_TX_PER; k++)
            out[k] = 0;
        return 0;
    }
    return sbx_wspr_tx_sample(mic, out);
}

static const struct gen_tx_mode wspr_mode = {
    .name    = "WSPR",
    .kind    = GEN_TX_WSPR,
    .src     = TXG_SRC_WSPR,
    .carrier = GEN_TX_FREQ,
    .modes   = 1u << RADIO_USB,
    .ask_s   = WSPR_TX_ASK_S,
    .start   = start,
    .stop    = sbx_wspr_tx_stop,
    .freq    = freq,
};

static int is_letter(char c)
{
    return c >= 'A' && c <= 'Z';
}

static int is_digit(char c)
{
    return c >= '0' && c <= '9';
}

int wspr_tx_message_ok(const char *call, const char *grid)
{
    char c[6];
    int n = call ? (int)strlen(call) : 0, k;

    if (!grid || strlen(grid) != 4 || grid[0] < 'A' || grid[0] > 'R' || grid[1] < 'A' || grid[1] > 'R' ||
        !is_digit(grid[2]) || !is_digit(grid[3]))
        return 0;
    /* the standard call, its digit third: "K1ABC" as " K1ABC" */
    if (n < 3 || n > 6)
        return 0;
    k = is_digit(call[1]) && !is_digit(call[2]) ? 1 : 0;
    if (n + k > 6)
        return 0;
    for (int i = 0; i < 6; i++)
        c[i] = i < k || i >= n + k ? ' ' : call[i - k];
    return (c[0] == ' ' || is_letter(c[0]) || is_digit(c[0])) && (is_letter(c[1]) || is_digit(c[1])) &&
           is_digit(c[2]) && (c[3] == ' ' || is_letter(c[3])) && (c[4] == ' ' || is_letter(c[4])) &&
           (c[5] == ' ' || is_letter(c[5])) && !(c[3] == ' ' && c[4] != ' ') && !(c[4] == ' ' && c[5] != ' ');
}

int wspr_tx_dbm_of(int pct)
{
    /* the WSPR levels from 20 dBm (0.1 W) up, and their mW */
    static const struct { int8_t dbm; uint16_t mw; } lv[] = {
        { 20, 100 }, { 23, 200 }, { 27, 500 }, { 30, 1000 }, { 33, 2000 }, { 37, 5000 }, { 40, 10000 },
    };
    long mw = (long)(pct < 1 ? 1 : pct > 100 ? 100 : pct) * 100;  /* pct % of 10 W */
    int dbm = lv[0].dbm;

    for (unsigned i = 0; i < sizeof lv / sizeof lv[0]; i++)
        if (lv[i].mw <= mw)
            dbm = lv[i].dbm;
    return dbm;
}

int32_t wspr_tx_wait_ms(int32_t utc_ms)
{
    int32_t in = utc_ms % 120000;

    if (utc_ms < 0)
        return 120000;
    if (in >= WSPR_TX_KEY_MS && in < WSPR_TX_LATE_MS)
        return 0;
    return (120000 - in + WSPR_TX_KEY_MS) % 120000;
}

#define DAY_MS 86400000

/* ms to the next start; the repeat's own minute. One missed, or the clock
 * set meanwhile: the next even minute */
static int32_t wait_ms(int32_t utc)
{
    int32_t d;

    if (w.due < 0 || utc < 0)
        return wspr_tx_wait_ms(utc);
    d = (w.due + WSPR_TX_KEY_MS - utc + DAY_MS) % DAY_MS;
    if (d > DAY_MS - (WSPR_TX_LATE_MS - WSPR_TX_KEY_MS))
        return 0;                       /* its start, a little late */
    if (d > w.every * 60000) {
        w.due = -1;
        d = wspr_tx_wait_ms(utc);
    }
    return d;
}

static void note(const char *what)
{
    format(w.note, sizeof w.note, "WSPR TX: %s", what);
    w.note_at = xTaskGetTickCount();
    LOGI("%s", w.note);
}

/* our call and grid: the FT8 settings', the grid the GPS's when it has a fix */
static int me(char *call, char *grid)
{
    struct settings s;
    char g[8];

    settings_get(&s);
    memcpy(call, s.ft8_call, sizeof s.ft8_call);
    call[sizeof s.ft8_call - 1] = 0;
    gps_grid(g);
    memcpy(grid, g[0] ? g : s.ft8_grid, 4);
    grid[4] = 0;
    return call[0] && strlen(grid) == 4 ? 0 : -1;
}

void wspr_tx_cancel(void)
{
    if (w.waiting || w.sending)
        note("stopped");
    w.waiting = 0;
    w.every = 0;
    gen_tx_disarm(GEN_TX_WSPR);         /* sending: gen_tx lets go at its next poll */
}

int wspr_tx_request(int every)
{
    int why;

    if (w.waiting || w.sending) {       /* pressed again: stop */
        wspr_tx_cancel();
        return TXG_OK;
    }
    /* everything that would make the press fail, before arming: arming
       disarms every other mode (the BBS's AUTO, the APRS timer; #109 A4) */
    why = gen_tx_check(&wspr_mode, radio.hz, radio.mode);
    if (why != TXG_OK) {
        note(why == TXG_LOCKED ? "locked (bench check first)" : gen_tx_why_text(why));
        return why;
    }
    if (me(w.call, w.grid)) {
        note("no call or grid (console: ft8 call, ft8 grid)");
        return TXG_LOCKED;
    }
    if (!wspr_tx_message_ok(w.call, w.grid)) {
        note("WSPR takes a plain call (no /) and a 4-character grid");
        return TXG_LOCKED;
    }
    if (ft8_rx_utc_ms() < 0) {
        note("no UTC time: the GPS on");
        return TXG_LOCKED;
    }
    why = gen_tx_arm(GEN_TX_WSPR);
    if (why != TXG_OK) {
        note(why == TXG_LOCKED ? "locked (bench check first)" : tx_guard_why_text(why));
        return why;
    }
    w.dbm = wspr_tx_dbm_of(tx_guard_ceiling_at(radio.hz, radio.mode, 1));
    w.bad = 0;
    w.every = WSPR_TX_EVERY_BENCHED && every >= WSPR_TX_EVERY_MIN && every <= WSPR_TX_EVERY_MAX && every % 10 == 0 ? every : 0;
    w.due = -1;
    w.hz = radio.hz;
    w.mode = radio.mode;
    w.waiting = 1;
    w.note[0] = 0;
    return TXG_OK;
}

void wspr_tx_poll(void)
{
    int32_t utc;
    int why;

    if (w.sending) {
        if (gen_tx_now() == &wspr_mode)
            return;
        w.sending = 0;
        switch (gen_tx_result()) {
        case GEN_TX_DONE: note(w.bad ? "not sent: the transmitter refused the message" : "sent once. TX again for another"); break;
        case GEN_TX_REFUSED: note("refused (the log says why)"); break;
        case GEN_TX_CUT: note("cut (SWR, TOT or its time)"); break;
        default: note("stopped"); break;
        }
        /* the repeat goes on after one sent, or refused with nothing latched */
        if (w.every && !w.bad && tx_guard_latched() == TXG_OK && gen_tx_armed(GEN_TX_WSPR) &&
            (gen_tx_result() == GEN_TX_DONE || gen_tx_result() == GEN_TX_REFUSED)) {
            w.waiting = 1;
            return;
        }
        w.every = 0;
        gen_tx_disarm(GEN_TX_WSPR);     /* one press, one transmission */
        return;
    }
    if (!w.waiting)
        return;
    if (!gen_tx_armed(GEN_TX_WSPR)) {   /* locked or disarmed meanwhile */
        w.waiting = w.every = 0;
        note("stopped");
        return;
    }
    if (w.every && (radio.hz != w.hz || radio.mode != w.mode)) {
        w.waiting = w.every = 0;
        gen_tx_disarm(GEN_TX_WSPR);
        note("stopped: the radio was tuned");
        return;
    }
    utc = ft8_rx_utc_ms();
    if (utc < 0 || wait_ms(utc))
        return;
    if (w.every) {
        int n;

        /* the seventh is due as the hour ends: its last moments waited out */
        tx_guard_auto_used(TXG_SRC_WSPR, 0, &n);
        if (n >= tx_guard_per_hour(TXG_SRC_WSPR))
            return;
        if (me(w.call, w.grid) || !wspr_tx_message_ok(w.call, w.grid)) {
            wspr_tx_cancel();           /* the call or grid changed to one it does not take */
            return;
        }
        w.dbm = wspr_tx_dbm_of(tx_guard_ceiling_at(radio.hz, radio.mode, 1));
    }
    why = gen_tx_start(&wspr_mode, radio.hz, radio.mode);
    if (w.every && (why == GEN_TX_BUSY || why == GEN_TX_NOT_READY))
        return;                         /* again at the next poll, or the slot is missed */
    w.waiting = 0;
    if (w.every)
        w.due = (utc - utc % 120000 + w.every * 60000) % DAY_MS;
    if (why != TXG_OK) {
        w.every = 0;
        gen_tx_disarm(GEN_TX_WSPR);
        note(why == TXG_NO_MODE ? "USB only" : gen_tx_why_text(why));
        return;
    }
    w.sending = 1;
}

int wspr_tx_busy(void)
{
    return w.waiting || w.sending;
}

int wspr_tx_status(char *out, int size)
{
    int32_t utc = ft8_rx_utc_ms();

    if (w.sending) {
        /* one press, one transmission: said before it goes and while it does, not only after (#234) */
        format(out, size, w.every ? "WSPR TX: %s %s %d dBm (TX: stop)" : "WSPR TX once: %s %s %d dBm (TX: stop)", w.call, w.grid, w.dbm);
        return 1;
    }
    if (w.waiting && w.every) {
        int s = utc < 0 ? 0 : (int)(wait_ms(utc) / 1000);

        format(out, size, "WSPR TX every %d min: %d dBm, next in %d:%02d (TX: stop)", w.every, w.dbm, s / 60, s % 60);
        return 1;
    }
    if (w.waiting) {
        format(out, size, "WSPR TX once: %s %s %d dBm in %d s (TX: stop)", w.call, w.grid, w.dbm,
                    utc < 0 ? -1 : (int)(wspr_tx_wait_ms(utc) / 1000));
        return 1;
    }
    if (w.note[0] && xTaskGetTickCount() - w.note_at < pdMS_TO_TICKS(NOTE_MS)) {
        format(out, size, "%s", w.note);
        return 1;
    }
    return 0;
}

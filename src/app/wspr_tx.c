/* WSPR transmit: see wspr_tx.h */
#include "FreeRTOS.h"
#include "task.h"
#include "ft8_rx.h"
#include "gen_tx.h"
#include "gps.h"
#include "lib.h"
#include "log.h"
#include "radio.h"
#include "settings.h"
#include "shackbox_wspr.h"
#include "tx_guard.h"
#include "wspr_tx.h"

#undef LOG_TAG
#define LOG_TAG "wspr"

#define NOTE_MS 15000                   /* a note shown this long */

static const struct gen_tx_mode wspr_mode = {
    .name    = "WSPR",
    .kind    = GEN_TX_WSPR,
    .src     = TXG_SRC_WSPR,
    .carrier = GEN_TX_FREQ,
    .modes   = 1u << RADIO_USB,
    .ask_s   = WSPR_TX_ASK_S,
    .start   = sbx_wspr_tx_start,
    .stop    = sbx_wspr_tx_stop,
    .freq    = sbx_wspr_tx_sample,
};

static struct {
    uint8_t waiting, sending;
    int dbm;
    char call[12], grid[5];
    char note[56];
    TickType_t note_at;
} w;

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
    gen_tx_disarm(GEN_TX_WSPR);         /* sending: gen_tx lets go at its next poll */
}

int wspr_tx_request(void)
{
    int why;

    if (w.waiting || w.sending) {       /* pressed again: stop */
        wspr_tx_cancel();
        return TXG_OK;
    }
    why = gen_tx_arm(GEN_TX_WSPR);
    if (why != TXG_OK) {
        note(why == TXG_LOCKED ? "locked (bench check first)" : tx_guard_why_text(why));
        return why;
    }
    w.dbm = wspr_tx_dbm_of(tx_guard_ceiling());
    if (me(w.call, w.grid) || sbx_wspr_set_message(w.call, w.grid, w.dbm)) {
        gen_tx_disarm(GEN_TX_WSPR);
        note("no call or grid (console: ft8 call, ft8 grid)");
        return TXG_LOCKED;
    }
    if (ft8_rx_utc_ms() < 0) {
        gen_tx_disarm(GEN_TX_WSPR);
        note("no UTC time: the GPS on");
        return TXG_LOCKED;
    }
    sbx_wspr_set_offset_hz(WSPR_TX_HZ_DEF);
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
        case GEN_TX_DONE: note("sent"); break;
        case GEN_TX_REFUSED: note("refused (the log says why)"); break;
        case GEN_TX_CUT: note("cut (SWR, TOT or its time)"); break;
        default: note("stopped"); break;
        }
        gen_tx_disarm(GEN_TX_WSPR);     /* one press, one transmission */
        return;
    }
    if (!w.waiting)
        return;
    if (!gen_tx_armed(GEN_TX_WSPR)) {   /* locked or disarmed meanwhile */
        w.waiting = 0;
        note("stopped");
        return;
    }
    utc = ft8_rx_utc_ms();
    if (utc < 0 || wspr_tx_wait_ms(utc))
        return;
    w.waiting = 0;
    why = gen_tx_start(&wspr_mode, radio.hz, radio.mode);
    if (why != TXG_OK) {
        gen_tx_disarm(GEN_TX_WSPR);
        note(why == TXG_NO_MODE ? "USB only" : why == TXG_LOCKED ? "not now (the radio busy or locked)"
                                                                : tx_guard_why_text(why));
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
        format(out, size, "WSPR TX: %s %s %d dBm (TX again: stop)", w.call, w.grid, w.dbm);
        return 1;
    }
    if (w.waiting) {
        format(out, size, "WSPR TX: %s %s %d dBm in %d s (TX again: stop)", w.call, w.grid, w.dbm,
                    utc < 0 ? -1 : (int)(wspr_tx_wait_ms(utc) / 1000));
        return 1;
    }
    if (w.note[0] && xTaskGetTickCount() - w.note_at < pdMS_TO_TICKS(NOTE_MS)) {
        format(out, size, "%s", w.note);
        return 1;
    }
    return 0;
}

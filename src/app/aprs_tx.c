/* APRS beacon: see aprs_tx.h */
#include "FreeRTOS.h"
#include "task.h"
#include "aprs_tx.h"
#include "gen_tx.h"
#include "gen_tx_text.h"
#include "lang.h"
#include "gps.h"
#include "lib.h"
#include "log.h"
#include "radio.h"
#include "settings.h"
#include "shackbox_aprs.h"
#include "tx_guard.h"

#undef LOG_TAG
#define LOG_TAG "aprs"

#define NOTE_MS 15000                   /* a note shown this long */

/* The beacon, kept by the gui task before the start and read by the voc
 * task once keyed (gen_tx_start publishes the mode after) */
static struct {
    uint8_t sending;                    /* started, until gen_tx has let go */
    char call[APRS_TX_CALL];
    int32_t lat_e6, lon_e6;
    uint16_t note;                      /* the last thing that happened: a screen word (ui/lang.h), 0 none */
    int8_t why;                         /* ... and the reason, for STR_APRS_TX_WHY */
    TickType_t note_at;
} b;

int aprs_tx_call(const char *call, char *out)
{
    int n = 0, ssid = APRS_TX_SSID, k;

    if (!call)
        return -1;
    for (; call[n] && call[n] != '-'; n++) {
        char c = call[n];

        if (n >= 6 || !((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')))
            return -1;
        out[n] = c >= 'a' ? (char)(c - 32) : c;
    }
    if (n == 0)
        return -1;
    if (call[n] == '-') {               /* its own SSID: 0..15 */
        const char *s = call + n + 1;

        if (!s[0] || (s[1] && s[2]))
            return -1;
        ssid = 0;
        for (k = 0; s[k]; k++) {
            if (s[k] < '0' || s[k] > '9')
                return -1;
            ssid = ssid * 10 + (s[k] - '0');
        }
        if (ssid > 15 || (k == 2 && s[0] == '0'))
            return -1;
    }
    if (ssid == 0) {
        out[n] = 0;
        return 0;
    }
    out[n++] = '-';
    if (ssid >= 10)
        out[n++] = '1';
    out[n++] = (char)('0' + ssid % 10);
    out[n] = 0;
    return 0;
}

/* the status line's next words: @id, with @why for STR_APRS_TX_WHY; the
   log has them in English */
static void note(unsigned id, int why)
{
    b.note = (uint16_t)id;
    b.why = (int8_t)why;
    b.note_at = xTaskGetTickCount();
    if (id == STR_APRS_TX_WHY)
        LOGI("APRS TX: %s", gen_tx_why_text(why));
    else
        LOGI("%s", lang_en(id));
}

/* a refusal's words: the beacon's own for the usual ones, else "APRS TX:"
   and the reason (tx_guard's, English) */
static void refused(int why)
{
    switch (why) {
    case TXG_TX_OFF: note(STR_APRS_TX_OFF, why); break;
    case TXG_LOCKED: note(STR_APRS_TX_LOCKED, why); break;
    case TXG_NO_MODE: note(STR_APRS_TX_FM_ONLY, why); break;
    case TXG_NO_OPERATOR: note(STR_APRS_TX_NO_OPERATOR, why); break;
    case GEN_TX_BUSY: note(STR_APRS_TX_BUSY, why); break;
    case GEN_TX_NOT_READY: note(STR_APRS_TX_NOT_READY, why); break;
    default: note(STR_APRS_TX_WHY, why); break;
    }
}

/* the voc task, once keyed: the station set and the frame queued (the
 * library's transmitter, empty unless it took the frame: an empty one
 * ends at once) */
static void start(void)
{
    if (sbx_aprs_set_call(b.call) || sbx_aprs_set_path(APRS_TX_PATH))
        return;
    sbx_aprs_set_deviation(APRS_TX_DEV_HZ);
    sbx_aprs_set_txdelay(APRS_TX_DELAY_FLAGS);
    if (sbx_aprs_send_position(b.lat_e6, b.lon_e6, APRS_TX_TABLE, APRS_TX_CODE, APRS_TX_COMMENT))
        return;
    sbx_aprs_tx_start();
}

static const struct gen_tx_mode aprs_mode = {
    .name    = "APRS",
    .kind    = GEN_TX_APRS,
    .src     = TXG_SRC_BEACON,
    .carrier = GEN_TX_FREQ,
    .modes   = 1u << RADIO_FM,
    .ask_s   = APRS_TX_ASK_S,
    .start   = start,
    .stop    = sbx_aprs_tx_stop,
    .freq    = sbx_aprs_tx_sample,
};

/* the GPS's position, both words from one fix: 0, or -1 none */
static int where(int32_t *lat, int32_t *lon)
{
    const volatile struct gps_state *p = &gps;     /* the GPS task writes it */

    for (int k = 0; k < 3; k++) {
        int32_t la = p->lat_e6, lo = p->lon_e6;

        if (!p->on || !p->fix)
            return -1;
        if (la == p->lat_e6 && lo == p->lon_e6) {
            if ((la == 0 && lo == 0) || la < -90000000 || la > 90000000 || lo < -180000000 || lo > 180000000)
                return -1;
            *lat = la;
            *lon = lo;
            return 0;
        }
    }
    return -1;                          /* moving under us: the next press */
}

int aprs_tx_beacon(void)
{
    struct settings s;
    int why;

    if (!tx_guard_enabled()) {
        refused(TXG_TX_OFF);
        return TXG_TX_OFF;              /* the master switch first */
    }
    aprs_tx_poll();                     /* the last one over (the page may have been closed) */
    if (b.sending || gen_tx_now() || radio_tx.on) {
        refused(GEN_TX_BUSY);           /* arming now would stop another mode's transmission */
        return GEN_TX_BUSY;
    }
    why = gen_tx_arm(GEN_TX_APRS);
    if (why != TXG_OK) {
        refused(why);
        return why;
    }
    settings_get(&s);
    s.ft8_call[sizeof s.ft8_call - 1] = 0;
    if (aprs_tx_call(s.ft8_call, b.call)) {
        gen_tx_disarm(GEN_TX_APRS);
        note(STR_APRS_TX_NO_CALL, 0);
        return TXG_LOCKED;
    }
    if (where(&b.lat_e6, &b.lon_e6)) {
        gen_tx_disarm(GEN_TX_APRS);
        note(STR_APRS_TX_NO_GPS, 0);
        return TXG_LOCKED;
    }
    why = gen_tx_start(&aprs_mode, radio.hz, radio.mode);
    if (why != TXG_OK) {
        gen_tx_disarm(GEN_TX_APRS);
        refused(why);
        return why;
    }
    b.sending = 1;
    note(STR_APRS_TX_SENDING, 0);
    return TXG_OK;
}

void aprs_tx_poll(void)
{
    if (!b.sending || gen_tx_now() == &aprs_mode)
        return;
    b.sending = 0;
    switch (gen_tx_result()) {
    case GEN_TX_DONE: note(STR_APRS_TX_SENT, 0); break;
    case GEN_TX_REFUSED: note(STR_APRS_TX_REFUSED, 0); break;
    case GEN_TX_CUT: note(STR_APRS_TX_CUT, 0); break;
    default: note(STR_APRS_TX_STOPPED, 0); break;
    }
    gen_tx_disarm(GEN_TX_APRS);         /* one press, one beacon */
}

void aprs_tx_stop(void)
{
    if (b.sending)
        gen_tx_disarm(GEN_TX_APRS);     /* gen_tx ends it at its next poll */
}

int aprs_tx_on_air(void)
{
    return b.sending;
}

int aprs_tx_status(char *out, int size)
{
    if (b.sending) {
        format(out, size, tr(STR_APRS_TX_SENDING_AS), b.call);
        return 1;
    }
    if (b.note && xTaskGetTickCount() - b.note_at < pdMS_TO_TICKS(NOTE_MS)) {
        if (b.note == STR_APRS_TX_WHY)
            format(out, size, tr(STR_APRS_TX_WHY), gen_tx_why_tr(b.why));
        else
            format(out, size, "%s", tr_id(b.note));
        return 1;
    }
    return 0;
}

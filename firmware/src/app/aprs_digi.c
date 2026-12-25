/* The APRS digipeater: see aprs_digi.h */
#include "aprs_digi.h"
#include "aprs_tx.h"
#include "gen_tx.h"
#include "lib.h"
#include "log.h"
#include "radio.h"
#include "settings.h"
#include "shackbox_aprs.h"
#include "shackbox_digi.h"
#include "tx_guard.h"

#undef LOG_TAG
#define LOG_TAG "aprs"

static volatile int sel;                /* the operator's choice: APRS_DIGI_* (gui writes, vfp reads) */
static volatile int applied = APRS_DIGI_OFF;   /* what the vfp last gave the library */
static volatile uint32_t repeats;       /* frames repeated (vfp writes, gui reads) */
static int sending;                     /* a repeat asked, its result awaited (vfp only) */

/* the voc task, once keyed: move the library's queued repeat into the
 * modulator (an empty one ends at once) and let it go. The frame keeps the
 * original sender and path with our call inserted (the library built it);
 * only the modulator's deviation and TXDELAY are set here. */
static void digi_start(void)
{
    sbx_aprs_set_deviation(APRS_TX_DEV_HZ);
    sbx_aprs_set_txdelay(APRS_TX_DELAY_FLAGS);
    sbx_aprs_tx_pending();              /* takes the digi frame if the channel is free */
    sbx_aprs_tx_start();
}

static const struct gen_tx_mode digi_mode = {
    .name    = "APRS digi",
    .kind    = GEN_TX_DIGI,
    .src     = TXG_SRC_DIGI,
    .carrier = GEN_TX_FREQ,
    .modes   = 1u << RADIO_FM,
    .ask_s   = APRS_TX_ASK_S,
    .start   = digi_start,
    .stop    = sbx_aprs_tx_stop,
    .freq    = sbx_aprs_tx_sample,
};

int aprs_digi_mode(void)
{
    return sel;
}

int aprs_digi_on(void)
{
    return sel != APRS_DIGI_OFF && gen_tx_armed(GEN_TX_DIGI);
}

void aprs_digi_off(void)
{
    sel = APRS_DIGI_OFF;                /* the vfp disables the library and clears the frame */
    gen_tx_disarm(GEN_TX_DIGI);         /* gen_tx ends any repeat under way */
}

int aprs_digi_set(int mode)
{
    struct settings s;
    char call[APRS_TX_CALL];
    int why;

    if (mode == APRS_DIGI_OFF) {
        aprs_digi_off();
        return TXG_OK;
    }
    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    settings_get(&s);
    s.ft8_call[sizeof s.ft8_call - 1] = 0;
    if (aprs_tx_call(s.ft8_call, call)) /* a call to answer to (SET > My Station) */
        return TXG_LOCKED;
    why = gen_tx_arm(GEN_TX_DIGI);      /* Transmit ON, unlocked, a touch just now */
    if (why != TXG_OK)
        return why;
    repeats = 0;
    sel = mode == APRS_DIGI_WIDE ? APRS_DIGI_WIDE : APRS_DIGI_FILLIN;
    LOGI("digi: %s", sel == APRS_DIGI_WIDE ? "wide" : "fill-in");
    return TXG_OK;
}

void aprs_digi_vfp(void)
{
    int want = sel;
    struct settings s;
    char call[APRS_TX_CALL];

    /* Transmit switched off, or the arming lost (the watchdog, another
     * mode armed): the digipeater goes off, like the timed beacon */
    if (want != APRS_DIGI_OFF && (!tx_guard_enabled() || !gen_tx_armed(GEN_TX_DIGI)))
        want = sel = APRS_DIGI_OFF;
    if (want != applied) {              /* apply the operator's choice to the library */
        if (want == APRS_DIGI_OFF) {
            sbx_digi_disable();
        } else {
            settings_get(&s);
            s.ft8_call[sizeof s.ft8_call - 1] = 0;
            if (aprs_tx_call(s.ft8_call, call) == 0 &&
                sbx_digi_enable(call, want == APRS_DIGI_WIDE ? 1 : 0, 2) == 0) {
                /* the default allowed band (6 m and up) stands */
            } else {
                sbx_digi_disable();
                want = sel = APRS_DIGI_OFF;     /* no call: cannot run */
            }
        }
        applied = want;
    }
    if (want == APRS_DIGI_OFF)
        return;

    sbx_digi_set_frequency(radio.hz);   /* the band check: out of band = no repeat */

    if (sending && gen_tx_now() != &digi_mode) {   /* a repeat finished */
        sending = 0;
        if (gen_tx_result() == GEN_TX_DONE)
            repeats++;
    }
    /* a frame waiting and the path free: key it through gen_tx (FM and the
     * band plan are gen_tx_start's checks; refused quietly if not).
     * Listen before transmit (M1): check the channel is clear HERE, in the
     * app's request path, BEFORE gen_tx_start keys the carrier. The
     * library's own channel-busy test in take_frame runs only in the voc
     * task once keyed, too late to stop the key-up; radio.squelch_open is
     * the live FM channel-busy reading. A busy channel holds the frame: it
     * stays pending and repeats on a later tick once the channel clears. */
    if (!sending && sbx_digi_pending() && !radio.squelch_open &&
        !gen_tx_now() && !radio_tx.on &&
        gen_tx_start(&digi_mode, radio.hz, radio.mode) == TXG_OK)
        sending = 1;
}

int aprs_digi_status(char *out, int size)
{
    const char *wait = "";

    if (sel == APRS_DIGI_OFF)
        return 0;
    /* L4: the automatic-transmit watchdog stops keying after Auto TX minutes
     * with no operator touch (tx_guard, TXG_NO_OPERATOR), but the digipeater
     * stays armed, so say it is waiting rather than look like it is still
     * repeating. Any key (or TX+ > Off, EXIT, SET > Function > Transmit OFF)
     * brings it back / stops it. Read-only tx_guard calls; nothing changed
     * there. */
    if (tx_guard_idle_ms() >= (uint32_t)tx_guard_auto_min() * 60000u)
        wait = ", waiting for operator";
    format(out, size, "APRS digipeater: %s, %lu repeated%s%s",
           sel == APRS_DIGI_WIDE ? "wide" : "fill-in", (unsigned long)repeats,
           radio.mode == RADIO_FM ? "" : " (FM only)", wait);
    return 1;
}

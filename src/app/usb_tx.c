/* The PC's sound on the air: see usb_tx.h. Keys only through gen_tx
 * (carrier GEN_TX_PC), armed only by TRANSMIT on its page. */
#include "FreeRTOS.h"
#include "task.h"
#include "gen_tx.h"
#include "radio.h"
#include "tx_guard.h"
#include "usb.h"
#include "usb_tx.h"

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

/* the radio task's: the level while it is on */
static struct {
    int probing;                        /* the probe asked on (live's first call) */
    uint32_t on_at, last_blk_at;
    int n, peak;                        /* the block being measured */
    uint32_t quiet_ms, loud_ms;
    volatile int last_peak;
    volatile int end;                   /* USB_TX_END_* of this one */
    int cat;                            /* this one started by the PC's PTT */
} w;

static volatile int cat_allowed;        /* CAT on the page: the PC's PTT may key PC TX */
static volatile int cat_starting;       /* begin() for the PC's PTT (start() takes it) */
static volatile int cat_on;             /* a CAT transmission asked, until the gui task sees it over
                                           (its end's note only: what keys and unkeys is w.cat) */

void usb_tx_probe_sample(int16_t s)
{
    int a = s < 0 ? -(int)s : s;

    if (!w.probing)
        return;
    if (a > w.peak)
        w.peak = a;
    if (++w.n < USB_TX_BLOCK)
        return;
    w.quiet_ms = w.peak < USB_TX_QUIET ? w.quiet_ms + 10 : 0;
    w.loud_ms = w.peak >= USB_TX_LOUD ? w.loud_ms + 10 : 0;
    w.last_peak = w.peak;
    w.last_blk_at = now_ms();
    w.n = w.peak = 0;
}

/* ------------------------------------------------------------ the gen_tx mode */

/* gen_tx's poll (the radio task), before it is keyed: w.cat is set by
   begin() already, as gen_tx_start takes it */
static void start(void)
{
    w.probing = 0;
    w.end = USB_TX_END_NONE;
    w.last_peak = 0;
}

/* the radio task, at the end (finish) */
static void stop(void)
{
    if (w.probing)
        radio_src_stream(0);            /* the probe off: the slot's words back */
    w.probing = 0;
    w.last_peak = 0;
}

/* the radio task, every poll while keyed: 1 go on, 0 over */
static int live(void)
{
    uint32_t now = now_ms();

    if (!w.probing) {                   /* keyed: watch the source from now */
        w.n = w.peak = 0;
        w.quiet_ms = w.loud_ms = 0;
        w.on_at = w.last_blk_at = now;
        w.probing = 1;
        radio_src_stream(1);
        return 1;
    }
    if (w.cat && !usb_civ_ready()) {
        w.end = USB_TX_END_LINK;        /* the PC's PTT gone with its link: off at once */
        cat_allowed = 0;                /* and the CAT session over */
        tx_guard_pctx_session(0);
    }
    else if (now - w.last_blk_at >= USB_TX_NO_PROBE_MS)
        w.end = USB_TX_END_NO_PROBE;    /* its level cannot be watched */
    else if (w.loud_ms >= USB_TX_LOUD_MS)
        w.end = USB_TX_END_LOUD;        /* at full scale: the PC's level too high */
    else if (now - w.on_at >= USB_TX_START_MS && w.quiet_ms >= USB_TX_QUIET_MS)
        w.end = USB_TX_END_QUIET;       /* the PC stopped sending */
    return w.end == USB_TX_END_NONE;
}

static const struct gen_tx_mode usb_mode = {
    .name    = "PC sound",
    .kind    = GEN_TX_USBAUDIO,
    .src     = TXG_SRC_USBAUDIO,
    .carrier = GEN_TX_PC,
    .modes   = 1u << RADIO_USB | 1u << RADIO_LSB,
    .ask_s   = USB_TX_ASK_S,
    .start   = start,
    .stop    = stop,
    .live    = live,
};

/* ------------------------------------------------------------ the gui task */

static int on;                          /* asked by TX, until gen_tx has let go */

/* the one start, for TX (the gui task) and for the PC's PTT (the remote
 * task): gen_tx's, with all its checks. One at a time, so start() marks
 * the transmission with the right one's cat. */
static volatile int starting;

static int begin(int cat)
{
    int why;

    taskENTER_CRITICAL();
    if (starting) {
        taskEXIT_CRITICAL();
        return TXG_LOCKED;              /* the other one is starting now */
    }
    starting = 1;
    cat_starting = cat;
    taskEXIT_CRITICAL();
    why = gen_tx_start(&usb_mode, radio.hz, radio.mode);
    if (why == TXG_OK)
        w.cat = cat;                    /* this transmission's: start() runs later, in gen_tx's poll */
    cat_starting = 0;
    starting = 0;
    return why;
}

int usb_tx_key(void)
{
    int why;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    usb_tx_poll();                      /* the last one over */
    if (on || gen_tx_now() || radio_tx.on)
        return TXG_LOCKED;              /* arming now would stop another mode's transmission */
    why = gen_tx_arm(GEN_TX_USBAUDIO);  /* the bench lock, a touch just now */
    if (why != TXG_OK)
        return why;
    why = begin(0);
    if (why != TXG_OK) {
        if (!cat_allowed)
            gen_tx_disarm(GEN_TX_USBAUDIO);
        return why;
    }
    on = 1;
    return TXG_OK;
}

int usb_tx_poll(void)
{
    if (cat_allowed && gen_tx_now() != &usb_mode && (!usb_civ_ready() || !tx_guard_pctx_in_session())) {
        int link = !usb_civ_ready();

        usb_tx_stop();                  /* the USB link gone, Transmit OFF, or the session over by itself */
        cat_on = 0;
        return link ? USB_TX_END_LINK : USB_TX_END_NONE;
    }
    if (cat_on && gen_tx_now() != &usb_mode && !on) {
        cat_on = 0;                     /* a CAT one over: armed still while CAT is on */
        return w.end;
    }
    if (!on || gen_tx_now() == &usb_mode)
        return USB_TX_END_NONE;
    on = 0;                             /* one touch, one transmission */
    if (!cat_allowed)
        gen_tx_disarm(GEN_TX_USBAUDIO);
    return w.end;
}

void usb_tx_stop(void)
{
    cat_allowed = 0;                    /* STOP or the page closed: the PC's PTT too */
    tx_guard_pctx_session(0);           /* and tx_guard's CAT session */
    if (on || cat_on || gen_tx_armed(GEN_TX_USBAUDIO))
        gen_tx_disarm(GEN_TX_USBAUDIO); /* gen_tx ends it at its next poll; usb_tx_poll the rest */
}

int usb_tx_busy(void)
{
    return on || (gen_tx_now() == &usb_mode && w.cat);
}

int usb_tx_cat_allow(int allow)
{
    int why;

    if (!allow) {
        usb_tx_stop();
        return TXG_OK;
    }
    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    usb_tx_poll();
    if (on || gen_tx_now() || radio_tx.on || !usb_civ_ready())
        return TXG_LOCKED;              /* something on the air, or no PC on the CI-V port */
    why = gen_tx_arm(GEN_TX_USBAUDIO);  /* the bench lock, a touch just now: the operator's choice */
    if (why != TXG_OK)
        return why;
    why = tx_guard_pctx_session(1);     /* the session's limits (tx_guard.h): the same touch */
    if (why != TXG_OK) {
        gen_tx_disarm(GEN_TX_USBAUDIO);
        return why;
    }
    cat_allowed = 1;
    return TXG_OK;
}

int usb_tx_cat_allowed(void)
{
    return cat_allowed && gen_tx_armed(GEN_TX_USBAUDIO) && tx_guard_pctx_in_session();
}

int usb_tx_cat_ptt(int ptt)
{
    if (!ptt) {
        int was = gen_tx_now() == &usb_mode && w.cat;   /* w.cat: this transmission's own */

        if (was)
            gen_tx_stop();              /* off at gen_tx's next poll (10 ms) */
        return was || usb_tx_cat_allowed() ? 0 : -1;
    }
    if (!tx_guard_enabled() || !usb_tx_cat_allowed())
        return -1;                      /* Transmit OFF; CAT not on, or another mode armed since */
    if (gen_tx_now() == &usb_mode && w.cat)
        return 0;                       /* on already: PTT said twice */
    if (on || gen_tx_now() || radio_tx.on)
        return -1;                      /* TX's own, or something else on the air */
    if (begin(1) != TXG_OK)
        return -1;
    cat_on = 1;
    return 0;
}

int usb_tx_locked(void)
{
    return gen_tx_locked(GEN_TX_USBAUDIO);
}

int usb_tx_peak(void)
{
    return w.probing ? w.last_peak : 0;
}

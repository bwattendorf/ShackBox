/* The PC's sound on the air: see usb_tx.h. Keys only through gen_tx
 * (carrier GEN_TX_PC), armed only by TRANSMIT on its page. */
#include "FreeRTOS.h"
#include "task.h"
#include "gen_tx.h"
#include "radio.h"
#include "tx_guard.h"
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
} w;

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

static void start(void)                 /* the gui task, before it is asked */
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
    if (now - w.last_blk_at >= USB_TX_NO_PROBE_MS)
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

static int on;                          /* asked, until gen_tx has let go */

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
    why = gen_tx_start(&usb_mode, radio.hz, radio.mode);
    if (why != TXG_OK) {
        gen_tx_disarm(GEN_TX_USBAUDIO);
        return why;
    }
    on = 1;
    return TXG_OK;
}

int usb_tx_poll(void)
{
    if (!on || gen_tx_now() == &usb_mode)
        return USB_TX_END_NONE;
    on = 0;                             /* one touch, one transmission */
    gen_tx_disarm(GEN_TX_USBAUDIO);
    return w.end;
}

void usb_tx_stop(void)
{
    if (on)
        gen_tx_disarm(GEN_TX_USBAUDIO); /* gen_tx ends it at its next poll; usb_tx_poll the rest */
}

int usb_tx_busy(void)
{
    return on;
}

int usb_tx_locked(void)
{
    return gen_tx_locked(GEN_TX_USBAUDIO);
}

int usb_tx_peak(void)
{
    return w.probing ? w.last_peak : 0;
}

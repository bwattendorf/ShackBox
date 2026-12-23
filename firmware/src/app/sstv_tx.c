/* SSTV send: see sstv_tx.h */
#include "gen_tx.h"
#include "lib.h"
#include "modes.h"
#include "radio.h"
#include "shackbox_sstv.h"
#include "sstv_pic.h"
#include "sstv_rx.h"
#include "sstv_tx.h"
#include "tx_guard.h"

/* the library's modes that end inside SSTV_TX_ASK_S, the shortest first
 * (PD120, 127 s, and the longer ones are over automatic transmit's 2
 * minutes: tx_guard's rules, tests/test_tx_guard.c key_caps);
 * the seconds are the library's (sbx_sstv_seconds, checked by
 * tests/test_sstv_tx.c), here so the gui task asks the library nothing */
const struct sstv_tx_mode sstv_tx_modes[SSTV_TX_MODES] = {
    { 6, 37, "Robot 36" },
    { 2, 59, "Martin M2" },
    { 4, 72, "Scottie S2" },
    { 7, 73, "Robot 72" },
    { 8, 90, "PD90" },
    { 3, 110, "Scottie S1" },
    { 1, 115, "Martin M1" },
};

/* The picture and the mode, kept by the gui task before the start and
 * read by the voc task once keyed (gen_tx_start publishes the mode after) */
static struct {
    uint8_t sending;                    /* started, until sstv_tx_poll has seen it over */
    uint8_t choice;
    volatile uint8_t bad;               /* the voc task: the encoder refused it */
    const uint8_t *pic;                 /* lent: SSTV_BMP_BYTES, the pixels at SSTV_BMP_OFF */
    uint32_t w, h;                      /* the mode's picture: the voc task's */
} t;

/* the encoder's line @y of the mode's picture (the voc task, inside
 * sbx_sstv_tx_read_freq): the page's 320 x 256 picture by the nearest
 * pixel, R, G, B from its RGB565 */
static void line(int y, uint8_t *rgb)
{
    const uint8_t *p = t.pic;
    uint32_t w = t.w, h = t.h;

    if (!p || !w || !h || y < 0 || (uint32_t)y >= h) {
        for (uint32_t x = 0; x < w * 3; x++)
            rgb[x] = 0;
        return;
    }
    {
        const uint8_t *row = p + SSTV_BMP_OFF + (uint32_t)y * SSTV_H / h * SSTV_W * 2;

        for (uint32_t x = 0; x < w; x++) {
            uint32_t sx = x * SSTV_W / w;
            uint16_t v = (uint16_t)(row[sx * 2] | row[sx * 2 + 1] << 8);    /* little-endian, as the BMP */
            int r = v >> 11 & 31, g = v >> 5 & 63, b = v & 31;

            rgb[x * 3] = (uint8_t)(r << 3 | r >> 2);
            rgb[x * 3 + 1] = (uint8_t)(g << 2 | g >> 4);
            rgb[x * 3 + 2] = (uint8_t)(b << 3 | b >> 2);
        }
    }
}

/* the voc task, once keyed: the encoder started on the lent picture; a
 * mode it does not take leaves nothing to send (it ends at once) */
static void start(void)
{
    int code = sstv_tx_modes[t.choice].code;

    t.w = sbx_sstv_width(code);
    t.h = sbx_sstv_height(code);
    t.bad = !t.w || !t.h || t.w > 1024 || !sbx_sstv_tx_start(code, SSTV_TX_RATE, line);
}

static int freq(int16_t mic, int16_t *out)
{
    uint32_t n = 0;

    (void)mic;
    if (!t.bad)
        n = sbx_sstv_tx_read_freq(out, LINK_TX_PER);
    for (uint32_t k = n; k < LINK_TX_PER; k++)
        out[k] = 0;                     /* the end: the carrier at the dial's offset 0 */
    return n == LINK_TX_PER;
}

/* any task, once gen_tx has let go (or the voc task's mode ended): the
 * picture given back to the receiver; the encoder is not pulled again */
static void stop(void)
{
    t.pic = 0;
    sstv_rx_unlend();
}

static const struct gen_tx_mode sstv_mode = {
    .name    = "SSTV",
    .kind    = GEN_TX_SSTV,
    .src     = TXG_SRC_SSTV,
    .carrier = GEN_TX_FREQ,
    .modes   = 1u << RADIO_USB,
    .ask_s   = SSTV_TX_ASK_S,
    .start   = start,
    .stop    = stop,
    .freq    = freq,
};

int sstv_tx_send(int choice, uint32_t hz, int radio_mode)
{
    const uint8_t *p;
    int why;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    sstv_tx_poll(0);                    /* the last one over (the page may have been closed) */
    if (!sstv_tx_mode_ok(radio_mode))
        return TXG_NO_MODE;
    if (choice < 0 || choice >= SSTV_TX_MODES)
        return TXG_NO_MODE;
    if (t.sending || gen_tx_now() || radio_tx.on)
        return GEN_TX_BUSY;             /* arming now would stop another mode's transmission */
    why = gen_tx_check(&sstv_mode, hz, radio_mode);   /* the rest of the refusals before arming, which */
    if (why != TXG_OK)                  /* disarms every other mode (#109 A4) */
        return why;
    why = gen_tx_arm(GEN_TX_SSTV);
    if (why != TXG_OK)
        return why;
    p = sstv_rx_lend();
    if (!p) {
        gen_tx_disarm(GEN_TX_SSTV);
        return SSTV_TX_NO_PICTURE;
    }
    t.pic = p;
    t.choice = (uint8_t)choice;
    t.bad = 0;
    why = gen_tx_start(&sstv_mode, hz, radio_mode);
    if (why != TXG_OK) {
        t.pic = 0;
        sstv_rx_unlend();
        gen_tx_disarm(GEN_TX_SSTV);
        return why;
    }
    t.sending = 1;
    return TXG_OK;
}

int sstv_tx_poll(int *result)
{
    if (!t.sending || gen_tx_now() == &sstv_mode)
        return 0;
    t.sending = 0;
    gen_tx_disarm(GEN_TX_SSTV);         /* one press, one picture */
    if (result)
        *result = t.bad ? GEN_TX_STOPPED : gen_tx_result();
    return 1;
}

void sstv_tx_stop(void)
{
    if (t.sending)
        gen_tx_disarm(GEN_TX_SSTV);     /* gen_tx ends it at its next poll */
}

int sstv_tx_on_air(void)
{
    return t.sending;
}

int sstv_tx_locked(void)
{
    return gen_tx_locked(GEN_TX_SSTV);
}

int sstv_tx_mode_ok(int mode)
{
    return mode == RADIO_USB;
}

int sstv_tx_choice(void)
{
    return t.choice;
}

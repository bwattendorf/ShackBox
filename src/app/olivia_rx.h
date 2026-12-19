/* Olivia receive (olivia_rx.c), for the OLIVIA page (olivia_ui.c): the
 * library's receiver (shackbox_olivia.h sbx_olivia_rx_*) run by the ft8
 * task (ft8_rx.c), which has the VFP context, the 16 kHz feed and its
 * conversion to 12 kHz. While the page asks (olivia_rx_on) FT8 receive
 * (the page's, Scout's and FT8 in Background's) gives way: the task feeds
 * Olivia instead, holding the receivers' work area as SBX_RXMODE_OLIVIA
 * (claimed before sbx_olivia_rx_init, let go when the page closes). WSPR
 * or another holder of the area keeps it: the page says it waits.
 *
 * Receive only: nothing here keys or transmits (olivia_tx.h sends). Our
 * receiver is tested against our own transmitter only, not against other
 * Olivia programs. */
#ifndef OLIVIA_RX_H
#define OLIVIA_RX_H

#include <stdint.h>

/* the modes offered: tones / bandwidth Hz, the usual first */
#define OLIVIA_MODES 6
struct olivia_mode {
    uint8_t tones;
    uint16_t bw_hz;
};
extern const struct olivia_mode olivia_modes[OLIVIA_MODES];

#define OLIVIA_TEXT_N 512               /* the page's text: the newest kept */

/* the gui task: receive in mode @mode_i (olivia_modes) centred at
 * @centre_hz (audio Hz), or stop (@on 0); a change starts a new receiver */
void olivia_rx_on(int on, int mode_i, int centre_hz);
/* the text received since @seq, the newest OLIVIA_TEXT_N bytes at most,
 * into @out (NUL-ended, @size bytes); returns the new seq (@seq: nothing new) */
uint32_t olivia_rx_text(char *out, int size, uint32_t seq);
void olivia_rx_clear(void);

struct olivia_rx_status {
    int on;                             /* the task feeds the receiver */
    int busy;                           /* the work area held by another mode */
    int bad;                            /* the receiver refused the mode or centre */
    int locked;                         /* on a signal */
    int quality;                        /* 0..100, noise about 33 */
    int offset_dhz;                     /* the signal off the centre, tenths of a Hz */
    uint32_t lost;                      /* audio dropped: the task fell behind, samples */
};
void olivia_rx_status(struct olivia_rx_status *out);

/* the ft8 task (ft8_rx.c) only */
int olivia_rx_wanted(void);             /* the page asks */
/* feed the receiver from the task's ring (@ring, @ring_n samples, @w
 * written so far) from *@r on; the work area claimed first, the receiver
 * (re)started as asked, the text read */
void olivia_rx_step(const int16_t *ring, uint32_t ring_n, uint32_t w, uint32_t *r);
void olivia_rx_push(const int16_t *x, int n);   /* the 12 kHz conversion's output */
void olivia_rx_let_go(void);            /* the page closed: the area given back */

#endif

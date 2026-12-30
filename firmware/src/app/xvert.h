/* Transverters (#158, xvert.c): the list on the card, the frequencies on the
 * air, and what a transmission through one may be. Decides only: nothing
 * here tunes or keys (xvert_run.c, xvert_ui.c; firmware/docs/TRANSVERTERS.md).
 *
 * \SHACKBOX\CONFIG\XVERT.CSV, one line each, the columns of Jose EA5SW's
 * QO-100 app (its idea, its file format and its examples; MIT, with thanks):
 *   name,rx_vfo,tx_vfo,if_rx_hz,lo_rx_hz,rx_high_side,if_tx_hz,
 *   tx_if_min_hz,tx_if_max_hz,lo_tx_hz,tx_high_side,link_rx_tx,duplex_hz,
 *   max_tx_pct
 * On the air: oscillator + radio, or (high side) oscillator - radio, which
 * turns the sideband over. link_rx_tx 1: the transmitter follows the dial,
 * on the air always duplex_hz from the receiver. max_tx_pct 0: receive only.
 * A line with anything doubtful in it is left out whole, never guessed at:
 * a wrong oscillator is a wrong frequency, a wrong limit a burnt mixer. */
#ifndef XVERT_H
#define XVERT_H
#include <stdint.h>

#define XVERT_MAX  8
#define XVERT_NAME 16
#define XVERT_AIR_MAX 300000000000ll    /* 300 GHz */

struct xvert {
    char name[XVERT_NAME];
    int64_t lo_rx, lo_tx, duplex;       /* Hz */
    uint32_t if_rx, if_tx;              /* where a pick starts */
    uint32_t tx_min, tx_max;            /* the radio's frequencies it may be sent */
    uint8_t rx_high, tx_high, link;
    uint8_t max_pct;                    /* the most RF POWER, % */
};

/* why a line, or a transmission, is refused */
enum {
    XVERT_OK,
    XVERT_COLUMNS,                      /* not 14 columns, or not a number */
    XVERT_BAD_NAME,                     /* none, or too long */
    XVERT_BAD_IF,                       /* no band the radio works a transverter on: 10, 6, 2 m, 70 cm */
    XVERT_BAD_PAIR,                     /* two bands that are not 2 m and 70 cm */
    XVERT_BAD_LIMITS,                   /* the transmit limits not in one band, or if_tx outside them */
    XVERT_BAD_SIDE,                     /* one side turned over and the other not: the radio has one mode for both */
    XVERT_BAD_AIR,                      /* nothing on the air there, or the link does not meet if_tx's limits */
    XVERT_BAD_POWER,
    XVERT_RX_ONLY,
    XVERT_TX_LIMITS,                    /* outside the transverter's transmit limits */
    XVERT_TX_POWER,                     /* more power than it takes */
    XVERT_WHYS
};
const char *xvert_why(int why);

/* The file's @n bytes at @text into @list; returns how many. *@bad the first
 * line left out (1 the file's first; 0 none), *@why its XVERT_ */
int xvert_parse(const char *text, uint32_t n, struct xvert list[XVERT_MAX], int *bad, int *why);

/* the frequency on the air for the radio's @hz; 0: none */
int64_t xvert_rx_air(const struct xvert *x, uint32_t hz);
int64_t xvert_tx_air(const struct xvert *x, uint32_t hz);
/* the radio's transmit frequency while it receives on @rx: *@tx, 1; 0: none
 * (outside the limits: shown so, never clamped). Not linked: if_tx */
int xvert_tx_for(const struct xvert *x, uint32_t rx, uint32_t *tx);
/* is the radio's @hz in the band it receives through it? */
int xvert_in_band(const struct xvert *x, uint32_t hz);
/* does it need SPLIT (the radio receives and transmits on two frequencies)? */
int xvert_split(const struct xvert *x);
/* may this go out through it: the radio's @hz at @pct RF POWER. XVERT_OK, or why not */
int xvert_may_tx(const struct xvert *x, uint32_t hz, int pct);
/* "10489.750.00 MHz": 10 Hz steps, as the main screen */
void xvert_text(char *t, int size, int64_t hz);

#endif

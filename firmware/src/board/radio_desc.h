/* What a radio is to its operator: bands, receivers, screen, keys, dials,
 * network. board/api.h's table says what the firmware drives; this one says
 * what is on the front panel and which frequencies it covers, so that a
 * second radio can be described (and tested) before anything runs on it.
 *
 * Only words: linked into the host tests and the simulator, into no image
 * for a radio. docs/ports/IC9700.md has the IC-9700's sources.
 *
 * A fact not known is said to be unknown, never guessed: RD_UNKNOWN is 0,
 * so a field left out reads as unknown, not as "no". */
#ifndef RADIO_DESC_H
#define RADIO_DESC_H

#include <stdint.h>
#include "keys.h"
#include "dials.h"

enum rd_known { RD_UNKNOWN, RD_NO, RD_YES };

#define RD_MAIN 0                       /* the receivers, by number */
#define RD_SUB  1
#define RD_ANY  (-1)                    /* a control that belongs to no receiver */

struct radio_desc_band {
    uint32_t lo, hi;                    /* Hz, both inside */
    const char *name;
};

struct radio_desc_key {
    const char *name;                   /* as printed on the radio */
    enum key key;                       /* what ShackBox knows it as; KEY_NONE: nothing yet */
    uint8_t keys_tx;                    /* 1: the radio's own transmit key */
    int8_t rx;                          /* the receiver it belongs to, or RD_ANY */
};

struct radio_desc_dial {
    const char *name;
    int8_t dial;                        /* enum dial, or -1: nothing in ShackBox yet */
    int8_t rx;
};

struct radio_desc {
    const char *name, *card_folder;
    uint8_t civ_addr;                   /* the maker's default */

    int receivers;
    /* the receiver whose band is transmitted on, normally and in satellite
     * mode; tx_rx_sat is -1 where there is no such mode. Split stays on the
     * same receiver */
    int8_t tx_rx, tx_rx_sat;
    const struct radio_desc_band *bands;    /* what it receives, rising */
    int n_bands;

    unsigned lcd_w, lcd_h;              /* to draw for */
    enum rd_known lcd_sure;             /* RD_UNKNOWN: an assumption, not a fact */
    const struct radio_desc_key *keys;
    int n_keys;
    const struct radio_desc_dial *dials;
    int n_dials;

    enum rd_known wifi, lan, bluetooth, gps, battery, sharc;
    enum rd_known usb_to_cpu;           /* the USB socket goes to the main CPU itself */
};

extern const struct radio_desc radio_desc_ic705, radio_desc_ic9700;

/* 1 if the radio receives at @hz */
int radio_desc_receives(const struct radio_desc *d, uint32_t hz);
/* the receiver whose frequency a key-up is on, in satellite mode or not;
 * -1: no such mode, nothing may be keyed */
int radio_desc_tx_rx(const struct radio_desc *d, int satellite);
/* a front-panel key by its printed name (letter case ignored); 0 if none */
const struct radio_desc_key *radio_desc_key(const struct radio_desc *d, const char *name);

#endif

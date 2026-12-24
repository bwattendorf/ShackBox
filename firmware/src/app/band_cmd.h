/* The console's "band NAME|FREQ" (band_cmd.c; app/ui_cmd.c runs it): the
 * radio to a band key (as a touch on it in the BAND popup: where that band
 * was left, else its default) or to a frequency (as F-INP: the mode kept),
 * for the control dashboard's band buttons (web/dashboard.js) and anyone
 * at the USB or the Wi-Fi console (TCP 7050 with its password, the web
 * page after its login). Receive tuning only: refused while transmitting
 * (radio_tx.on, or a mode sending); it never touches Transmit, the power
 * or tx_guard, which judges any later transmit on the new frequency as
 * ever. Pure: the parse and the decision; the caller tunes. */
#ifndef BAND_CMD_H
#define BAND_CMD_H

#include <stdint.h>

enum band_cmd_result {
    BANDC_KEY,                          /* *@out a band key's index: tune it */
    BANDC_HZ,                           /* *@out a frequency in Hz: tune it */
    BANDC_TX,                           /* refused: transmitting */
    BANDC_BAD,                          /* not a band's name nor a number */
    BANDC_RANGE,                        /* a number the receiver does not cover */
};

struct band_cmd_radio {
    int (*key_named)(const char *name); /* a band key's index by its name ("20M", any case), -1 none */
    int (*can_tune)(uint32_t hz);       /* drivers/radio.h radio_can_tune */
    int transmitting;                   /* radio_tx.on or a mode sending */
};

/* @arg: a band's name ("20m"), Hz ("14074000"), MHz with one dot
 * ("14.074"), or as the radio shows it ("14.074.000") */
int band_cmd(const char *arg, const struct band_cmd_radio *r, uint32_t *out);
/* the result's words for the console ("ok", "refused: transmitting" ...) */
const char *band_cmd_text(int result);

#endif

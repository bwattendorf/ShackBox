/* An uplink for a card app that follows a satellite (kit_uplink.c; #27,
 * docs/SAT_UPLINK.md): the receiver stays where the app tunes it
 * (kit_radio.h), and the operator's own PTT goes out on the uplink: SPLIT,
 * cross-band when it takes two bands, the access tone, and the other
 * sideband for a satellite that inverts.
 *
 * It keys nothing and asks for no transmission. While the app is open and
 * no uplink is on, tx_guard refuses every key-up (a downlink is on the
 * dial). kit_uplink_set() has to be said again within TX_GUARD_SAT_MS, or
 * tx_guard holds, and cuts a transmission that is on. Transmit OFF, the
 * power, the SWR trip, the band plan and the rest hold as everywhere.
 *
 * LOCKED: KIT_UPLINK_BENCHED is 0 until the check in docs/SAT_UPLINK.md.
 * "uplink unlock" on the USB console opens it for that check, at 1 % and
 * not saved.
 *
 * In RAM only: nothing of it is there once the app has ended. One task. */
#ifndef KIT_UPLINK_H
#define KIT_UPLINK_H

#include <stdint.h>

#ifndef KIT_UPLINK_BENCHED
#define KIT_UPLINK_BENCHED 0
#endif

enum {
    KIT_UP_ON,                          /* the PTT sends there now */
    KIT_UP_LOCKED,                      /* all well but the lock: held */
    KIT_UP_SEGMENT,                     /* not in a satellite segment (tx_guard_sat_segment), or outside the band plan */
    KIT_UP_PAIR,                        /* the radio cannot receive on the one and send on the other */
    KIT_UP_TONE,                        /* no such CTCSS tone */
};

struct kit_uplink {
    uint32_t down_hz;                   /* where the receiver is */
    uint32_t hz;                        /* where the PTT sends now, Doppler counted */
    uint32_t centre_hz, half_hz;        /* the satellite's own uplink, and how far from it anything may go */
    int mode;                           /* KIT_*, the transmitter's */
    int tone_dhz;                       /* CTCSS, tenths of a hertz; 0 none (FM only) */
};

void kit_uplink_hold(void);             /* nothing goes out */
/* set, or held and why: KIT_UP_*. While sending nothing moves: what is on
 * the air goes on */
int kit_uplink_set(const struct kit_uplink *u);
int kit_uplink_sending(void);           /* 1: the radio is transmitting, or on its way there or back */
int kit_uplink_locked(void);
int kit_uplink_cmd(int argc, char **argv);      /* the console's "uplink [unlock|lock]" */

#endif

/* The radio, as a card app sees it (docs/APP_PLATFORM.md "The radio kit").
 * An app names no driver, register, FPGA word or board address: it asks
 * here, and a port to another radio writes kit_radio.c again and leaves
 * the apps as they are.
 *
 * Every call names a receiver, @rx: 0 (KIT_RX_MAIN) the main one, up to
 * kit_rx_count() - 1. The IC-705 has one; a radio with a second (the
 * IC-7110) says 2 here, and an app that only knows the main one still
 * works. A receiver that is not there is refused (-1), never taken for
 * the main one.
 *
 * Receive only: nothing here keys the radio, turns Transmit ON or sets a
 * power. Any task, unless said. */
/* SDK: private */
/* An app of ours that transmits asks gen_tx (app/gen_tx.h), which asks
 * tx_guard. */
/* SDK: public */
#ifndef KIT_RADIO_H
#define KIT_RADIO_H

#include <stdint.h>

#define KIT_RX_MAIN 0

/* the modes: the numbers of the hand-over and the settings file (radio.h
 * RADIO_*; kit_radio.c checks they are the same) */
enum { KIT_LSB, KIT_USB, KIT_CW, KIT_CWR, KIT_RTTY, KIT_AM, KIT_FM, KIT_WFM };
/* the receive paths that give the raw FM discriminator, 12.5 and 6.25 kHz
 * wide: modes to tune to while a listener asks for it (kit_listen.h
 * KIT_LISTEN_DISC). The loudspeaker is silent in them */
#define KIT_DISC_12K5 9
#define KIT_DISC_6K25 13
/* the same in a channel 20 kHz wide, for 25 kHz channels (AIS) */
#define KIT_DISC_25K (KIT_DISC_12K5 | 0x100)
#define KIT_MODE_KEEP (-1)              /* kit_rx_tune: the mode it is in */

#define KIT_S_NONE (-1000)              /* no S-meter reading yet (ui/smeter.h UI_SMETER_NONE) */

struct kit_rx {
    int up;                             /* it receives; 0 not started yet, or failed */
    uint32_t hz;                        /* where it is, or is going (a tune asked for) */
    int mode;                           /* KIT_*, or a digital voice mode's number past them */
    int s_db;                           /* the S-meter, dB over S9 (-54 S0); KIT_S_NONE */
    int open;                           /* the squelch: 1 the audio is on */
    int cw_pitch;                       /* CW's pitch, Hz */
    int volume;                         /* the AF knob, 0..255 */
    int rf_gain;                        /* 0..255, 255 full */
    int sql;                            /* the squelch, 0..255 */
    int att;                            /* the attenuator: 1 in, 0 out, -1 none on this band or mode */
};

int kit_rx_count(void);
/* receiver @rx as it is now: 0, or -1 (none such; @out all 0) */
int kit_rx_get(int rx, struct kit_rx *out);
/* 1 if @rx can receive @hz in @mode (KIT_MODE_KEEP: in the one it is in) */
int kit_rx_can(int rx, uint32_t hz, int mode);
/* tuned there, soon (kit_rx_get says so at once): 0, or -1 and left alone */
int kit_rx_tune(int rx, uint32_t hz, int mode);
int kit_rx_volume(int rx, int v);       /* 0..255: 0, or -1 */
int kit_rx_rf_gain(int rx, int gain);   /* 0..255: 0, or -1 */
int kit_rx_sql(int rx, int v);          /* 0..255: 0, or -1 */
int kit_rx_att(int rx, int on);         /* the attenuator in or out: 0, or -1 (none on this band) */
/* one line of @rx's scope: @bins levels (0..255) from @lo_hz over @span_hz,
 * and where in it the receiver listens (its offset, RIT, counted). The gui
 * task; good until its next pass. 0, or -1 (no scope now; @out all 0).
 * kit_scope.c: an app that asks links it */
struct kit_scope {
    const uint8_t *line;
    int bins;
    uint32_t lo_hz, span_hz, at_hz;
};
int kit_rx_scope(int rx, struct kit_scope *out);
/* the receive audio of @rx, 16 kHz, a sample at a time to @take from the
 * radio's task (which must be quick: a ring); 0 stops it. One taker a
 * receiver, the last asked for. 0, or -1 */
#define KIT_RX_RATE 16000
int kit_rx_audio(int rx, void (*take)(int16_t s));
/* "USB", "CW-R", "DV" ..; "" not a mode */
const char *kit_mode_name(int mode);
int kit_mode_channel(int mode);         /* 1: FM or a digital voice mode, on a channel of its own */

/* SDK: private */
/* the kit's own (app_kit.c, the radio's task): a sample of @rx's audio */
void kit_rx_sample(int rx, int16_t s);

/* SDK: public */
#endif

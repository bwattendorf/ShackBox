/* DTMF home automation (home.c), MENU > DIGITAL > HOME: DTMF heard on
 * the receive audio, *PIN CODE # (home_seq.h), looked up in
 * \SHACKBOX\CONFIG\HOME.CSV (home_cfg.h), and the code's action sent over Wi-Fi:
 * an HTTP GET or POST (http_req.h) or an MQTT PUBLISH (mqtt_pkt.h), one at
 * a time through tcp_client.h. Receive only: nothing here transmits.
 *
 * Lazy: nothing until the page is first opened (home_open: the memory,
 * HOME.CSV read); the task "home" starts at the first ON or TEST; the
 * audio feed (radio_audio_use RADIO_AUDIO_HOME) runs only while ON. ON is
 * not kept across a restart: off at power-on.
 *
 * Who does what: the gui task asks (home_open, home_set_on, home_test,
 * home_reload) and reads (home_get, home_name); the radio task gives the
 * samples (home_sample); the remote task, the card's owner, reads the file
 * (home_card_poll); the task "home" decodes and acts. Every attempt is
 * logged (never the PIN, a password or a URL's path) and kept in a short
 * history for the page. */
#ifndef HOME_H
#define HOME_H

#include <stdint.h>
#include "home_cfg.h"

#define HOME_HIST     4                 /* attempts shown */
#define HOME_TEXT     64

enum { HOME_CARD_NONE, HOME_CARD_WAIT, HOME_CARD_OK, HOME_CARD_MISSING, HOME_CARD_ERROR };

struct home_status {
    int open;                           /* home_open done */
    int on;                             /* listening */
    int card;                           /* HOME_CARD_* */
    int codes, bad, first_bad;          /* HOME.CSV: codes, lines skipped, the first one */
    int have_pin, have_mqtt;
    uint32_t freq_hz;                   /* #freq; 0 any */
    int off_freq;                       /* ON, but the radio is not on #freq */
    uint32_t locked_s;                  /* the lockout's seconds left; 0 none */
    int wrong;                          /* wrong PINs in a row */
    int busy;                           /* an action under way */
    int no_mem;                         /* the task not made: not the room in the heap */
    char heard[28];                     /* the last digits heard, the PIN's as 'x' */
    char last[HOME_TEXT];               /* the last action and what came of it */
    char hist[HOME_HIST][HOME_TEXT];    /* the attempts, newest first */
    uint32_t stack_free;                /* the task's stack never used, bytes; 0 no task */
    uint32_t seq;                       /* counts the changes */
};

/* the gui task */
void home_open(void);                   /* the page opened: memory, HOME.CSV read (once) */
void home_set_on(int on);
void home_test(int i);                  /* entry @i's action now, without DTMF */
void home_reload(void);                 /* HOME.CSV read again */
void home_get(struct home_status *s);
int home_name(int i, char *out);        /* entry @i's name into @out (HOME_NAME_MAX + 1): 1, or 0 none */

void home_sample(int16_t s);            /* the radio task: a sample of the 16 kHz feed */
void home_card_poll(void);              /* the remote task: HOME.CSV, when asked */

#endif

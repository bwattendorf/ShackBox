/* Picture alert (pic_alert.c): a D-STAR picture is coming in, and is the
 * operator told of it now? Pure: no OS, no screen, no radio; host tested
 * (tests/test_pic_alert.c). pic_alert_ui.c shows and sounds what it says.
 *
 * Nothing here transmits. */
#ifndef PIC_ALERT_H
#define PIC_ALERT_H

#include <stdint.h>

#define PA_STAY_MS  8000                /* the small picture stays this long after its end */
#define PA_GAP_MS   5000                /* two beginnings heard at least this far apart */

enum { PA_QUIET, PA_BEGUN, PA_WHOLE, PA_PARTS };        /* the sound: none, begun, ended whole, ended with parts missing */

struct pa_in {
    unsigned id;                        /* the picture (pic_status live_id); 0 none since the start */
    int on, got, all;                   /* coming in; its parts here, and all of them */
    int page;                           /* the PICTURE page is open: seen */
    int off, no_beep;                   /* SET > Function > Picture Alert */
    int sending;                        /* the radio sends: neither shown nor heard */
};

struct pa_state {
    unsigned id;                        /* the last one told of */
    int on;                             /* it was coming in */
    int box, mark;                      /* to be shown: the small picture, "PIC" on the status bar */
    int heard;                          /* a beginning was heard, at: */
    uint32_t heard_at, ended_at;
};

/* every turn of the screen: a PA_* sound to be made now */
int pa_step(struct pa_state *s, const struct pa_in *in, uint32_t now);
void pa_shut(struct pa_state *s);       /* the small picture closed by hand: this one's not again */

#endif

/* The radio's own short beeps (beep.c), stock's two:
 *   the key beep      a key, or a touch: SET > Function > Beep Level, OFF
 *                     the default, else 20..100 %
 *   the standby beep  the other station's over has ended, in a digital
 *                     voice mode: SET > DV Set > Standby Beep, OFF the default
 * On the speaker or the headset, at the AF gain. NEVER TRANSMITTED: nothing
 * sounds while the radio sends. In a digital voice mode the voice's own
 * line plays them (voc_cmd.h voc_beep), else the side tone line
 * (morse_play.h), which takes the receive audio's place meanwhile. */
#ifndef BEEP_H
#define BEEP_H

#include "input.h"

#define BEEP_LEVELS 5                   /* settings beep_level: 0 OFF, 1..5: 20 % each; over: OFF */

int beep_level_ok(int v);               /* a saved value as 0..BEEP_LEVELS */
int beep_level_next(int v);             /* the row touched: OFF 20 .. 100 % OFF */
/* every input event, in the gui task: a key or a touch going down beeps */
void beep_input(const struct input_event *e);
void beep_over(void);                   /* a call received over the air has ended (call_ui.c) */

#endif

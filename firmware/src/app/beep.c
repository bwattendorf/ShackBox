/* The key beep and the standby beep: see beep.h */
#include <stdint.h>
#include "alert_tone.h"
#include "beep.h"
#include "lib.h"
#include "morse_play.h"
#include "radio.h"
#include "settings.h"
#include "voc_cmd.h"

#define KEY_HZ  1500

int beep_level_ok(int v)
{
    return v > 0 && v <= BEEP_LEVELS ? v : 0;
}

int beep_level_next(int v)
{
    return (beep_level_ok(v) + 1) % (BEEP_LEVELS + 1);
}

void beep_input(const struct input_event *e)
{
    struct morse_tone t;
    uint8_t level;

    if (e->from_start || !(e->type == INPUT_KEY ? e->value : e->type == INPUT_TOUCH && e->id == TOUCH_DOWN))
        return;
    SETTINGS_FIELD(beep_level, &level);
    if (!(level = (uint8_t)beep_level_ok(level)) || radio_tx.on)
        return;
    if (RADIO_MODE_DV(radio.mode)) {
        voc_beep(ALERT_TONE_KEY, level);
        return;
    }
    if (morse_play_greeting())          /* the greeting, an alert or the last beep: it goes on */
        return;
    memset(&t, 0, sizeof t);
    t.wpm = 35;                         /* a dit: 34 ms */
    t.weight = 50;
    t.pitch = KEY_HZ;
    t.volume = 2 * level;
    t.rise_ms = 4;
    (void)morse_play_greet("E", &t);
}

void beep_over(void)
{
    uint8_t on;

    SETTINGS_FIELD(standby_beep, &on);
    if (on == 1)
        voc_beep(ALERT_TONE_OVER, 3);
}

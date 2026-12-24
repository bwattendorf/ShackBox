/* SET > Function's power save rows (sleep.c, issue #127): the screen
 * dimmed, then asleep (the backlight off) after a time with nothing
 * touched, and on the
 * battery the Wi-Fi, Bluetooth and GPS modules off while it sleeps.
 *
 *   Sleep   OFF, 1, 2, 5, 10 or 30 min: the backlight off. The LCD panel
 *           itself stays on: lcd_off() hands its pins back and lcd_on()
 *           restarts the sub-CPU too, so neither is safe to wake from.
 *   Dim     OFF, 15, 30 or 60 s: the backlight down to its darkest
 *           (DISPLAY_PWM_MIN) until the next input. A dim screen can still
 *           be read, so the input that brightens it acts as well.
 *   Wi-Fi, Bluetooth, GPS   each OFF (the default) or ON: switched off
 *           while asleep on the battery, when nothing uses it (sleep_run.c
 *           says what uses each), and back on as it wakes or external
 *           power comes. The operator's switch and the card's files are
 *           never changed: a module switched off by hand stays off.
 *
 * It wakes on any key, dial or touch, a transmission (PTT, any key-up),
 * and the receiver hearing something: the squelch opening, or a DV call
 * coming in. The input that wakes a sleeping screen is only that: the
 * press, its moves and its release are dropped, as the screen saver's.
 * While transmitting it never dims or sleeps. Nothing here keys, changes
 * Transmit or the power, or touches the receiver.
 *
 * The logic alone, the same on the radio and in the tests: no hardware
 * is called; sleep_run.c gathers what it reads and does what it says. */
#ifndef SLEEP_H
#define SLEEP_H

#include <stdint.h>
#include "input.h"

#define SLEEP_SAVED_ON   0x5A           /* nap_wifi, nap_bt, nap_gps: exactly this is ON */
#define SLEEP_CODE_BASE  0xB0           /* sleep_code: + the time's index + 1 */
#define SLEEP_DIM_BASE   0xD0           /* dim_code: + the time's index + 1 */
#define SLEEP_EAT_MS     2000           /* the waking press's release, waited for at most */

#define SLEEP_TIMES 5
extern const uint8_t sleep_minutes[SLEEP_TIMES];        /* 1, 2, 5, 10, 30 */
#define SLEEP_DIMS 3
extern const uint8_t sleep_dim_seconds[SLEEP_DIMS];     /* 15, 30, 60 */

/* the modules it may switch off: bits */
enum { SLEEP_R_WIFI = 1, SLEEP_R_BT = 2, SLEEP_R_GPS = 4 };
#define SLEEP_R_ALL (SLEEP_R_WIFI | SLEEP_R_BT | SLEEP_R_GPS)

struct sleep_cfg {
    int min;                            /* 0 OFF, or one of sleep_minutes */
    int dim_s;                          /* 0 OFF, or one of sleep_dim_seconds */
    unsigned nap;                       /* SLEEP_R_* to switch off while asleep on the battery */
};

/* the settings' bytes 934..938 (settings.h) into @c; anything not one of
 * the codes is OFF */
void sleep_cfg_load(struct sleep_cfg *c, uint8_t sleep, uint8_t dim, uint8_t wifi, uint8_t bt, uint8_t gps);
uint8_t sleep_code_of(int min);         /* the byte for @min; 0 (OFF) for anything else */
uint8_t sleep_dim_code_of(int s);       /* the byte for @s seconds; 0 (OFF) for anything else */
uint8_t sleep_nap_code_of(int on);      /* SLEEP_SAVED_ON or 0 */
int sleep_next_min(int min);            /* a touch on the row: OFF, 1, 2, 5, 10, 30, OFF */
int sleep_next_dim(int s);              /* OFF, 15, 30, 60, OFF */

enum sleep_state { SLEEP_AWAKE, SLEEP_DIM, SLEEP_ASLEEP };

struct sleep {
    uint32_t last;                      /* ms: the last input or wake */
    uint8_t state;                      /* enum sleep_state */
    uint8_t eat;                        /* 1: the waking press, its release not seen yet */
    uint8_t heard;                      /* the receiver heard something at the last tick */
    uint8_t napped;                     /* SLEEP_R_* it switched off and is to put back */
};
void sleep_init(struct sleep *s, uint32_t now);

/* An input at @now (ms): 1 when it only wakes the screen and is to be
 * dropped (with the press, its moves and its release) */
int sleep_input(struct sleep *s, const struct input_event *e, uint32_t now);

/* Every 100 ms or so: @tx transmitting, @heard the receiver hearing
 * something now (the squelch open, a DV call). The state now. */
enum sleep_state sleep_tick(struct sleep *s, const struct sleep_cfg *c, int tx, int heard, uint32_t now);

/* The modules, after sleep_tick: @on those the operator has on, @busy
 * those something uses now, @battery 1 on the battery alone. *@off: the
 * ones to switch off now; returns the ones to switch back on now (only
 * ones it switched off, and only if the operator still has them on). */
unsigned sleep_radios(struct sleep *s, const struct sleep_cfg *c, unsigned on, unsigned busy, int battery,
                      unsigned *off);

#endif

/* SET > Function's Power Save rows, run in the gui task (sleep_run.c,
 * issue #127; the rules: sleep.h). The rows themselves are menu_ui.c's:
 *
 *   Sleep                     OFF, 1, 2, 5, 10, 30 min
 *   Backlight Dim             OFF, 15, 30, 60 s
 *   Wi-Fi Off Asleep (Batt)   OFF / ON
 *   BT Off Asleep (Batt)      OFF / ON
 *   GPS Off Asleep (Batt)     OFF / ON
 *
 * each saved at once (settings.h bytes 934..938), all OFF by default.
 * What "in use" means for each module, so that it is left on:
 *   Wi-Fi      a browser on the web page, a network console or TCI
 *              client, the hotspot's or Field Day's socket, a TCP stream
 *              (Winlink, the gateway list) opening or open
 *   Bluetooth  a headset connected or its audio up, a search or pairing,
 *              its PTT held
 *   GPS        the track log on, the APRS beacon timer running, the
 *              hotspot's socket (its position)
 * Nothing here keys or changes Transmit or the power: it reads radio_tx.on
 * and the receiver's squelch, and switches the backlight (display_ui.c)
 * and the three modules only. */
#ifndef SLEEP_RUN_H
#define SLEEP_RUN_H

#include "input.h"

/* the gui task, each input before the pages see it: 1 when it only woke
 * the screen, and is to be dropped */
int sleep_run_input(const struct input_event *e);
/* the gui task, every 100 ms (display_ui_tick): the state now (enum
 * sleep_state, sleep.h); the modules switched as sleep_radios says */
int sleep_run_tick(void);

#endif

/* The BLUETOOTH page (bt_ui.c), SET > Bluetooth Set.
 *
 *                         BLUETOOTH SET
 *   Bluetooth        [ OFF | ON ]
 *   Status           Connected: Test Headset, audio on
 *   AF Output        [ AUTO | SPK | HEADSET | BOTH ]
 *   Paired (touch the headset to use)
 *     > Test Headset          headset
 *       Test Meter            data
 *   [SEARCH] [PAIR] [FOUND] [YES] [NO]                       [ return ]
 *
 * Each kept in the settings: bt_off, bt_out (radio_audio_out), bt_addr
 * (bt_prefer). Picking a headset restarts the module, which then connects
 * it (about 10 s); with Bluetooth OFF it is kept for the next ON. Three
 * devices show at a time: more (the module keeps up to BT_DEVS), the MAIN
 * dial scrolls them, and the list's title says so.
 *
 * SEARCH has the module search (bt_scan: its headset search, then its
 * data device search, 20 s each; STOP ends it) and shows what it found,
 * every device whatever its class: name, kind (from its class of device)
 * and address, whole here (the log and console mask it). Touch one, then
 * PAIR (bt_pair). When the module asks, the status line says so and YES
 * and NO show: a PIN typed after YES, or a passkey to type on the device
 * (a keyboard) or say YES to. FOUND / PAIRED switch the lists. Closing the
 * page stops a search or pairing and gives the found list's memory back.
 * Search and pairing follow stock's frames, not yet seen on the radio. */
#ifndef BT_UI_H
#define BT_UI_H

#include "lvgl.h"

void bt_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void bt_ui_update(void);                /* often, while it is open */
void bt_ui_dial(int steps);             /* the MAIN dial: the paired list scrolled */
void bt_ui_closed(void);                /* @root deleted */

#endif

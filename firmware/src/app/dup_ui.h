/* SET > Function > Duplex Offset: a keypad over the page for the repeater
 * shift of the band tuned (10 m, 6 m, 2 m, 70 cm), in kHz. OK goes the way
 * of the console's "dup offset" (cp_tune_dup): the same limits (duplex.h),
 * saved the same, refused while the radio transmits or a code plug channel
 * is picked or left. It sets a number and nothing else: DUP-/DUP+ stays as
 * it is, nothing keys, and tx_guard checks the transmit frequency at each
 * key-up as before. The GUI task. */
#ifndef DUP_UI_H
#define DUP_UI_H
#include <stdint.h>
#include "lvgl.h"

/* over @root from @top down, for the band of @hz; a note if it has none */
void dup_ui_open(lv_obj_t *root, int top, uint32_t hz);
int dup_ui_back(void);                  /* EXIT: 1 if the keypad was open (closed now) */
void dup_ui_closed(void);               /* the page is gone, and the keypad with it */
#endif

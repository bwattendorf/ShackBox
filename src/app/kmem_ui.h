/* MENU > DIGITAL > KEYER (kmem_ui.c): the CW keyer's eight memories.
 *
 *   > M1  CQ TEST N0CALL TEST                        [SEND]  (each filled
 *     M2  K1ABC 599 001                              [LOAD]  in from the
 *     ...                                            [SAVE]  fields below; a
 *                                                            memory that cannot
 *   [CALL K1ABC] [NR 001] [RST 599] [CUT 0=T]                be made says why)
 *   TX: Transmit OFF (SET > Function > Transmit)
 *   KEYER.TXT: 8 memories read
 *
 * The memories' text is \SHACKBOX\CONFIG\KEYER.TXT, written on a PC
 * ("1=CQ TEST {MYCALL} TEST", kmem.h); without it the library's contest
 * defaults stand, and SAVE writes them out as a start. MYCALL is SET > My
 * Station's call, GRID its grid; CALL and NR are typed here. A touch
 * or MULTI picks a memory.
 *
 * SEND goes through kmem_send() only (kmem.h): refused while Transmit is
 * OFF, and refused (locked) with it ON too, since this firmware has no CW
 * keying path yet; the note says which. The file's buffer is lent from
 * the heap while the page is open. Where each key goes: kmem_layout.h. */
#ifndef KMEM_UI_H
#define KMEM_UI_H

#include "lvgl.h"

void kmem_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void kmem_ui_update(void);              /* often, while it is open */
void kmem_ui_closed(void);              /* @root deleted: the buffer back */
void kmem_ui_dial(int steps);           /* MULTI: the memory picked */

#endif

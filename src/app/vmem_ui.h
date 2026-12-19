/* MENU > DIGITAL > VOICE MEM (vmem_ui.c, docs/VMEM.md): eight voice
 * memories of the receive audio, on the card. A row (or MULTI) picks a
 * memory; REC records the receive audio into it (20 s at most; STOP ends
 * it, and it is saved), PLAY plays it through the speaker in place of the
 * receive audio, DELETE (touched twice) removes its file. MIC records
 * the radio's microphone instead (vmem.h: marked as the microphone's; each
 * row says MIC or RX). SEND sends it, a MIC clip only (97.113)
 * into the transmitter (vmem_send.h: NOT bench-tested, locked until its
 * bench check, refused while the ARM's transmit audio is compiled off);
 * STOP while it is read or sent. The memory (about 81 KB) is lent while
 * the page is open (vmem_open); closing stops a recording unsaved. */
#ifndef VMEM_UI_H
#define VMEM_UI_H

#include "lvgl.h"

void vmem_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void vmem_ui_update(void);
void vmem_ui_closed(void);
void vmem_ui_dial(int steps);           /* MULTI: the memory picked */

#endif

/* Screen capture to the card (capture.c): SET > Function > Screen Capture
 * saves the current screen to \SHACKBOX\PICTURE\SCRNnnnn.BMP, a 24-bit
 * Windows bitmap (capture_bmp.h). The page (any task) asks; the remote
 * task, the card's owner, reads the frame buffer and streams the file in
 * 64 KB parts (no copy of the whole screen in the heap). Only that folder
 * is written; nothing is read from the card but its own list of names (to
 * pick the next number). It never keys the radio or touches transmit. */
#ifndef CAPTURE_H
#define CAPTURE_H

#include "capture_bmp.h"                /* CAP_NAME_LEN, the BMP encoder */

enum { CAP_IDLE, CAP_BUSY, CAP_DONE, CAP_FAILED };

void capture_ask(void);                 /* any task */
/* CAP_*; *@result the last one's 0 or E_ code; @name (>= CAP_NAME_LEN + 1)
 * the last file's name, "" until one is written */
int capture_state(int *result, char *name, int namesz);
void capture_poll(void);                /* the remote task */

#endif

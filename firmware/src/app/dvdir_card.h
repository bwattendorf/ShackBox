/* DVDIR.BIN, DV GW SETUP's LIST (hotspot_ui.c): \SHACKBOX\CONFIG\DVDIR.BIN
 * (sd_paths.h DVDIR_FILE; docs/DVDIR_FORMAT.md, made on a PC by
 * tools/dvdir_fetch.py) read by the remote task, the card's owner
 * (dvdir_card_poll, main.c card_poll), into the heap while the LIST page
 * is open, and given back when it closes. Read only. The gui task opens
 * and browses it (sbx_dvdir_*, one task); this file only loads bytes. */
#ifndef DVDIR_CARD_H
#define DVDIR_CARD_H

#include <stdint.h>

#define DVDIR_CARD_MAX (512u * 1024u)   /* read at most: ~3,900 entries */

enum { DVC_IDLE, DVC_LOADING, DVC_READY, DVC_FAILED };
/* why it failed */
enum { DVW_NOFILE, DVW_BIG, DVW_HEAP, DVW_EMPTY, DVW_READ };

/* gui task: the page opens (1) or closes (0). After a close the buffer is
 * not used again (sbx_dvdir_close first); the remote task frees it. */
void dvdir_card_want(int on);
/* gui task: DVC_*; DVC_READY: the bytes in *@data, *@n; DVC_FAILED: why
 * (DVW_*) in *@why */
int dvdir_card_state(const uint8_t **data, uint32_t *n, int *why);
/* the remote task's turn */
void dvdir_card_poll(void);

#endif

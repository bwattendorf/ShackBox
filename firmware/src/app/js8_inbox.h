/* JS8 store-and-forward inbox and one-hop relay (js8_inbox.c), for the
 * card app JS8.BIN (apps/js8/js8_app.c). It wraps shackbox-modes'
 * sbx_js8_inbox_* (crates/js8 inbox.rs, shackbox_js8.h): a MSG or MSG TO:
 * heard directed at us is kept as a note, a QUERY MSGS from a station
 * queues that station's notes to be delivered, and a `>` relay (only when
 * relaying is turned on) queues the text to send on. The notes keep in one
 * card file, \SHACKBOX\CONFIG\JS8INBOX.BIN.
 *
 * NO SETTINGS BYTE: the relay switch is in RAM and OFF at every start, and
 * the notes are the card file. Nothing here keys a radio. A delivery or a
 * relay is handed to the operator as text to send: js8_inbox_pending gives
 * the next line and the app sends it through js8_tx.h (gen_tx, tx_guard),
 * which the operator starts; the inbox never asks to transmit itself.
 *
 * The inbox's memory is a static block in this module (a few kB, not on a
 * stack). Logic only: host-tested in tests/test_js8_inbox.c; the app
 * wiring (feed from js8_rx, the card file in card_poll, the console) and
 * the screen are built and tried on the radio at the merge. */
#ifndef JS8_INBOX_H
#define JS8_INBOX_H

#include <stdint.h>
#include "shackbox_js8.h"

/* Make an empty inbox (clears the relay switch and the pending queue).
 * Call once when the app starts; safe to call again (starts over). Returns
 * 0, or -1 if the static block is too small (then the inbox is off). */
int js8_inbox_init(void);
int js8_inbox_ok(void);                 /* the inbox was made */

/* A completed message heard (sbx_js8_message's joined text) directed at
 * us, our call @my_call, at UTC @utc_s (0 if the clock was unknown).
 * Returns the kind (SBX_JS8_INBOX_IGNORE / STORED / QUERY / RELAY) and
 * acts on it: STORED marks the store changed; QUERY queues the asking
 * station's notes for delivery; RELAY queues the text ONLY if relaying is
 * on. Never keys. */
int js8_inbox_feed(const char *my_call, const char *text, uint32_t utc_s);

int js8_inbox_count(void);
int js8_inbox_note(int i, struct sbx_js8_note *out);  /* 0, -1, -9 */
void js8_inbox_remove(int i);
void js8_inbox_clear_all(void);

/* The relay switch: RAM only, OFF at every start. While off, a relay heard
 * for us is noted but never queued to send. */
int js8_inbox_relay(void);
void js8_inbox_set_relay(int on);

/* The next text the operator may send (a relay we accepted, or a queued
 * delivery): its length into @buf (@cap bytes, NUL-ended), or 0 if none.
 * The app sends it through js8_tx; the inbox never keys. */
int js8_inbox_pending(char *buf, int cap);
/* The front line was sent (or dropped): drop it, and mark its note
 * delivered if it was a delivery. */
void js8_inbox_pending_done(void);
int js8_inbox_pending_count(void);
/* Queue note @i's delivery text (<to> MSG <body>) to send. */
void js8_inbox_queue_deliver(int i);

/* The card file \SHACKBOX\CONFIG\JS8INBOX.BIN: the app reads it into a buffer and
 * gives it here; and asks for the bytes to write back when dirty. */
void js8_inbox_load(const uint8_t *buf, uint32_t len);
uint32_t js8_inbox_save(uint8_t *buf, uint32_t cap);   /* bytes, or 0 (too small) */
uint32_t js8_inbox_save_len(void);
int js8_inbox_dirty(void);              /* the store changed since the last save */
void js8_inbox_saved(void);             /* the app wrote the file: clear dirty */

/* The page's view (js8_ui.c's INBOX). The inbox stays its one task's: that
 * task calls js8_box_serve often, which does what the page asked and
 * writes the view when it changed; the gui task only copies it and asks.
 * A note is named by the text that delivers it, never by its number, which
 * moves when another is removed. Nothing here keys: SENT is said after the
 * operator's own OK sent the text (js8_tx.h) and it was over. */
#define JS8_BOX_N    32                 /* the library's most */
#define JS8_BOX_TEXT 128                /* "<to> MSG <body>" */
struct js8_box_note {
    char from[SBX_JS8_INBOX_CALL];      /* who left it */
    char text[JS8_BOX_TEXT];            /* what delivers it */
    uint8_t sent;
};
struct js8_box {
    int n, relay, waiting;              /* notes; relaying on; texts asked for */
    char front[JS8_BOX_TEXT];           /* the first of those, "" none */
    struct js8_box_note note[JS8_BOX_N];        /* the newest first */
};
enum { JS8_BOX_RELAY = 1, JS8_BOX_SENT, JS8_BOX_DELETE, JS8_BOX_DROP };
void js8_box_serve(void);
int js8_box_ask(int what, const char *text);    /* 0; -1 the last one not done yet */
uint32_t js8_box_seq(void);             /* changes with the view */
int js8_box_get(struct js8_box *out);   /* 0; -1 it was changing: ask again */

#endif

/* MESSAGES.BIN's card store (apps/messages/msg_store.c): the SD card side,
 * on the remote task (the card's owner), and a small hand-off so the gui
 * task (messages_ui.c) can ask for card work without touching the card
 * itself. The messages live in \SHACKBOX\MESSAGES as MSGnnnnn.TXT, plain
 * text (the library's layout, shackbox_traffic.h); two draft files keep a
 * half-finished form across a power cut. Nothing here transmits, and the
 * library's own FFI is called only by the gui task, never here. */
#ifndef MSG_STORE_H
#define MSG_STORE_H

#include <stdint.h>
#include "msg_form.h"

#define MSG_LIST_MAX 48                 /* the most saved files the list shows */
#define MSG_LABEL_LEN 40

struct msg_entry {
    char name[13];                      /* MSGnnnnn.TXT, or a draft's file name */
    uint8_t kind;                       /* enum msg_kind */
    uint8_t is_draft;                   /* 1 for a draft file */
    char label[MSG_LABEL_LEN];
};

/* ---- the gui task asks ---- (each 1 if the store was idle and took it,
 * 0 if it is busy with another request) */
int msg_store_list(void);               /* read the folder again */
int msg_store_save(const char *name, const uint8_t *doc, int len);
int msg_store_load(const char *name);   /* into the shared buffer */
int msg_store_remove(const char *name);

/* ---- the gui task reads ---- */
unsigned msg_store_done(void);          /* grows by one each finished request */
int msg_store_result(void);             /* the last finished request's 0/E_ code */
int msg_store_busy(void);               /* a request is in flight */
int msg_store_card(void);               /* 1 if the card and the folder are there */

int msg_store_count(void);              /* entries in the snapshot (<= MSG_LIST_MAX) */
const struct msg_entry *msg_store_entry(int i);
unsigned msg_store_next_num(void);      /* the next free MSGnnnnn number */
const char *msg_store_draft_name(enum msg_kind kind);  /* the draft file for a kind */

const uint8_t *msg_store_doc(int *len); /* the document a LOAD read (valid after done) */

/* ---- the remote task ---- */
void msg_store_ready(void);             /* card_ready: make the folder, list once */
void msg_store_poll(void);              /* card_poll: carry out one pending request */

#endif

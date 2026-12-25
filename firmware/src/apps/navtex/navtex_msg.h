/* NAVTEX's pure parts (navtex_msg.c), no FreeRTOS or LVGL, so the host
 * test (tests/test_navtex_msg.c) can take them apart:
 *
 * - the messages heard: a list of the newest NAVTEX_LIST, their texts in
 *   one arena of NAVTEX_ARENA bytes (the oldest dropped to make room);
 * - the page's filter: a bit for each station letter (B1) and each kind
 *   (B2). ITU-R M.540-2 Annex II § 2.1.2 and § 6: kinds A, B and D, and
 *   any message numbered 00, are never filtered out; the IMO NAVTEX
 *   Manual adds L. A message filtered out is still kept (and saved):
 *   only the list hides it, and the page says how much it hides
 *   (M.540-2 § 2.1.3);
 * - the card's file for a message: its name (B1B2B3B4.TXT, a letter
 *   added if that is taken) and its text.
 *
 * The decoder (shackbox-modes, include/shackbox_navtex.h) gives a message's
 * text with LF line ends, '*' for characters it lost, and only once the
 * header ZCZC B1B2B3B4 came in whole. */
#ifndef NAVTEX_MSG_H
#define NAVTEX_MSG_H

#include <stdint.h>

#define NAVTEX_LIST  32                 /* messages kept */
#define NAVTEX_ARENA 16384              /* bytes of text for all of them */
#define NAVTEX_TEXT  4096               /* one message's text at most (the decoder's) */
#define NAVTEX_ALL   0x3FFFFFFu         /* every letter A..Z in a mask */

struct navtex_entry {
    char station, subject;              /* B1, B2 */
    uint8_t serial;                     /* B3B4, 0..99 */
    uint8_t complete;                   /* ended with NNNN */
    uint8_t saved;                      /* 1: on the card, as name[]; 2: AUTO SAVE passes it by */
    uint8_t cut;                        /* the text was longer than kept */
    uint16_t errors;                    /* characters lost */
    uint16_t len;                       /* text bytes in the arena */
    uint16_t off;                       /* where in the arena */
    uint16_t date, time;                /* when heard, FAT format; date 0 unknown */
    uint32_t hz;                        /* the frequency it was heard on (the station's) */
    uint32_t id;                        /* counts every message added */
    char name[13];                      /* the card's file, once saved */
};

struct navtex_list {
    struct navtex_entry e[NAVTEX_LIST];     /* oldest first */
    int n;
    uint32_t next_id;
    uint16_t used;                          /* arena bytes in use */
    char arena[NAVTEX_ARENA];
};

void navtex_list_clear(struct navtex_list *l);
/* a message in; its text (@len bytes, not NUL-terminated) cut to
 * NAVTEX_TEXT; the oldest messages dropped until it fits. Returns its
 * index (always n - 1). */
int navtex_list_add(struct navtex_list *l, char station, char subject, int serial, int complete,
                    int errors, const char *text, int len, uint32_t hz, uint16_t date, uint16_t time);
/* the index of the message with this id, -1 if it has been dropped */
int navtex_list_find(const struct navtex_list *l, uint32_t id);
const char *navtex_list_text(const struct navtex_list *l, int i);    /* not NUL-terminated: e[i].len */

/* M.540-2 § 2.1.2: never filtered out */
int navtex_mandatory(char subject);
int navtex_shows(char station, char subject, int serial, uint32_t stations, uint32_t subjects);
/* the kinds and stations the masks hide that may be hidden (for the page) */
int navtex_hidden_kinds(uint32_t subjects);
int navtex_hidden_stations(uint32_t stations);
/* the shown messages' indexes, newest first, into @out (room for
 * NAVTEX_LIST); returns how many */
int navtex_list_shown(const struct navtex_list *l, uint32_t stations, uint32_t subjects, int *out);

/* the kind in words (IMO NAVTEX Manual's subject indicators) */
const char *navtex_kind_name(char subject);

/* the file's name: "OA01.TXT", or with a letter "OA01A.TXT".."OA01Z.TXT"
 * if @taken says the plain one is; @try_n 0 plain, 1..26 A..Z. 0, or -1
 * (try_n out of range). @out 13 bytes. */
int navtex_file_name(char *out, char station, char subject, int serial, int try_n);
/* the file's contents into @out (@cap bytes): ZCZC B1B2B3B4, the text,
 * NNNN, then a line saying when (e->date/time), where and how it was
 * received; CR LF line ends. Returns the length; the text is cut to fit. */
int navtex_file_text(char *out, int cap, const struct navtex_entry *e, const char *text);

#endif

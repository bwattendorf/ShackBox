/* Files of a card app's own (docs/MAKE_AN_APP.md): read and written whole,
 * in the app's own folder on the card, \SHACKBOX\APPDATA\NAME (NAME: the
 * first 8 letters of app_def.name). The folder is made by the first write.
 *
 * One task owns the card, and it is not the page's: a page asks, and looks
 * at kit_file_state() in its update() until it is no longer
 * KIT_FILE_BUSY. For that the app hands the kit two of its hooks:
 *
 *     .card_poll = kit_file_poll,
 *     .card_busy = kit_file_busy,      (EXIT waits for a save to end)
 *
 * One file at a time. The gui task, but for those two. */
#ifndef KIT_FILE_H
#define KIT_FILE_H

#include <stdint.h>

#define KIT_FILE_MAX (64 * 1024)        /* the longest file, or part of one (kit_file_read_at), bytes */

enum {
    KIT_FILE_IDLE,                      /* nothing asked yet, or cancelled */
    KIT_FILE_BUSY,                      /* asked; not done yet */
    KIT_FILE_DONE,                      /* read (kit_file_len bytes), or saved */
    KIT_FILE_NONE,                      /* no such file (yet) */
    KIT_FILE_NO_CARD,
    KIT_FILE_TOO_BIG,                   /* the file is longer than the buffer */
    KIT_FILE_FAILED,                    /* the card gave an error; the log says which */
};

/* NAME.EXT for @name: 1 to 8 of A-Z 0-9 _ -, a dot, 1 to 3 of the same.
 *
 * Read @name into @buf, at most @cap bytes. The bytes are the file's own:
 * no NUL is added. @buf is written before the state says DONE, and must
 * stay until then (or until kit_file_cancel).
 * Write @len bytes at @data as @name, in place of the file there was. They
 * are copied at once: @data is free again when this returns.
 * 0, or -1: a bad name, a length over KIT_FILE_MAX, no memory, or one
 * asked for before is not done yet. */
int kit_file_read(const char *name, void *buf, uint32_t cap);
int kit_file_write(const char *name, const void *data, uint32_t len);

/* A part of a file, which may be of any size (put on the card with a card
 * reader): from its byte @at, at most @cap bytes (KIT_FILE_MAX at most) into
 * @buf, as kit_file_read. kit_file_len() then says how many came: fewer than
 * @cap at the file's end, 0 past it. kit_file_size(): the whole file's. */
int kit_file_read_at(const char *name, uint32_t at, void *buf, uint32_t cap);
uint32_t kit_file_size(void);

int kit_file_state(void);               /* KIT_FILE_* of the last one asked for */
uint32_t kit_file_len(void);            /* the bytes of a file just read */

/* a page that closes: @buf of a read is not touched after this. A write
 * that was asked for is still done. */
void kit_file_cancel(void);

/* app_def.card_poll and app_def.card_busy (the remote task) */
void kit_file_poll(void);
int kit_file_busy(void);

#endif

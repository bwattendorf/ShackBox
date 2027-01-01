/* One line of a card's text list changed or added, the rest of the file
 * byte for byte as it was (csv_edit.c): SCANNER.CSV's ADD, REPEATER.CSV's
 * SAVE. The remote task's, the card's owner.
 *
 * The new file is written whole under another name first (NAME.TMP), read
 * from the old one a few sectors a turn. Then the old one becomes NAME.OLD
 * (the one before it deleted) and the new one NAME. A power cut anywhere
 * leaves the old list under its own name, or, between the two renames,
 * NAME.TMP whole and no NAME: csv_edit_recover, called before the list is
 * read, gives it its name. */
#ifndef CSV_EDIT_H
#define CSV_EDIT_H

#include <stdint.h>
#include "fat.h"

#define CSV_EDIT_TEXT 250               /* the new line's room, without its end (the repeater list's reader takes 256) */

struct csv_edit {
    uint32_t dir, size, at;             /* the old file: its size, the next byte to read */
    const char *name, *tmp, *old;
    uint32_t target, line;              /* the line to replace, from 1 (0: add one at the end); the line now */
    int there;                          /* the old file is there */
    int last;                           /* the last byte written; -1 none */
    int n;                              /* in out[] */
    struct fat_reader rd;
    char text[CSV_EDIT_TEXT + 1];
    uint8_t in[512] __attribute__((aligned(4)));
    uint8_t out[2048] __attribute__((aligned(4)));
};

/* @text for line @target of @name in @dir, or after its last; no such file:
 * one made, @head (a header line, or 0) first. 0 or an E_ code */
int csv_edit_begin(struct csv_edit *e, uint32_t dir, const char *name, const char *tmp, const char *old,
                   uint32_t target, const char *head, const char *text);
/* @sectors more: 1 go on, 0 done (the new list in its place), or an E_
 * code: the list as it was */
int csv_edit_step(struct csv_edit *e, int sectors);
/* given up before it is done: the half copy deleted */
void csv_edit_drop(struct csv_edit *e);
/* before @name is read: after a power cut between the two renames, the
 * finished copy given its name; a half copy beside a list deleted */
void csv_edit_recover(uint32_t dir, const char *name, const char *tmp);

#endif

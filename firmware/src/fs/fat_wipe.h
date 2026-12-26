/* A small file taken off the card for good (fat_wipe.c): its own sectors
 * overwritten with zeros where they are, read back, then the file deleted.
 * fat_write() of zeros does not do it: it writes to new clusters and gives
 * the old ones back as they were. What a card's own controller keeps in
 * places no program reaches is not reached here either.
 *
 * The task that owns the card (as all of fat.h). */
#ifndef FAT_WIPE_H
#define FAT_WIPE_H

#include <stdint.h>

#define FAT_WIPE_MAX (64u * 512u)       /* the biggest file: 32 KB on a card of the smallest clusters */

/* File @name in @dir wiped and deleted. 0; E_NOFILE; E_TOOBIG (the file
 * left as it is); the card's error, or E_UNUSABLE when the zeros do not
 * read back: the file is then still there and may be partly zeros, so ask
 * again. The first sector goes first: a power cut in the middle leaves a
 * file without its beginning, never a whole one. */
int fat_wipe(uint32_t dir, const char *name);

#endif

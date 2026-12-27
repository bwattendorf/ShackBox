/* Load a pack from the card through its PACK.TXT (pack.h, docs/SD_LAYOUT.md
 * "Pack manifests"). One gate for every pack kind - a language, fonts,
 * icons, a theme - so the rule is in one place: a pack is used only when
 * its PACK.TXT is a whole manifest of the kind asked for; a missing, bad,
 * oversize or wrong-kind manifest, no heap and a card error all leave the
 * built-in default in use. Nothing here ever stops the start.
 *
 * The remote task (the card's owner) calls it. It reads PACK.TXT into a
 * small heap block (PACK_MAX, whole sectors), checks it with pack_use, and
 * frees the block; it never keeps memory and never allocates on the stack
 * (for the radio's small task stacks). No float. */
#ifndef PACK_CARD_H
#define PACK_CARD_H

#include <stdint.h>
#include "pack.h"

enum {                                  /* pack_card_read's answer */
    PACK_CARD_USE = 0,                  /* the pack may be used; *p filled */
    PACK_CARD_NONE,                     /* no PACK.TXT: the built-in default */
    PACK_CARD_NOCARD,                   /* no card */
    PACK_CARD_WRONG,                    /* a manifest, but not the kind wanted */
    PACK_CARD_BAD,                      /* PACK.TXT is not a usable manifest */
    PACK_CARD_NOMEM,                    /* no heap to read it */
    PACK_CARD_ERROR,                    /* the card failed while reading it */
};

/* Folder @dir's PACK.TXT read and checked for kind @want. The return is a
 * PACK_CARD_ above; only PACK_CARD_USE fills *@p (else *@p is emptied).
 * @why, if given (@why_n > 0), gets a short reason for the log on any
 * answer but PACK_CARD_USE. */
int pack_card_read(uint32_t dir, enum pack_kind want, struct pack *p, char *why, int why_n);

/* A PACK_CARD_ code in words, for the log; "ok" for PACK_CARD_USE. */
const char *pack_card_why(int r);

#endif

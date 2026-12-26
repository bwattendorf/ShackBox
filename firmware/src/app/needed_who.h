/* What a list knows of a station for its needed mark beyond what was heard
 * (needed_who.c): its US state and, where the call does not tell it surely,
 * its entity, from the operator's saved online records (LOOKUP.BIN, through
 * stn_card.h). The screen's task only; it never touches the card itself. */
#ifndef NEEDED_WHO_H
#define NEEDED_WHO_H

struct needed_extra;

/* Fill @x's state (into @st) and entity for @call, as far as they are
 * known surely; @x->grid, if set, is what the station sent. Not for a
 * portable call (its record is the home station's), nor when the record's
 * place is another grid than the one sent. Asked of the card's owner the
 * first time: the answer is there a little later. */
void needed_who(struct needed_extra *x, const char *call, char st[3]);

/* 1, once, a little after a needed_who() that had to wait: ask again. */
int needed_who_due(void);

#endif

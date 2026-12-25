/* What app/stn_cp.c needs of the code plug's card file (app/cp_card.h),
 * for test_stn_card.c, which gives it the library's reader over a file in
 * memory. In a tree with app/cp_card.h that one is included instead. */
#ifndef CP_CARD_H
#define CP_CARD_H

#include "shackbox_codeplug.h"

enum { CPC_NONE, CPC_CHECKING, CPC_READY, CPC_BAD };
int cp_card_state(void);
void *cp_card_reader(void);

#endif

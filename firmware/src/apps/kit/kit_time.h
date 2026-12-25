/* The clock an app times its own work with: lib.h ticks(), TICKS_PER_MS of
 * them a millisecond on this radio (docs/APP_PLATFORM.md "The portability
 * rule": an app includes this, not board.h). */
#ifndef KIT_TIME_H
#define KIT_TIME_H

#include "board.h"
#include "lib.h"

#ifndef TICKS_PER_MS
#error "the board says how many ticks() a millisecond has"
#endif

#endif

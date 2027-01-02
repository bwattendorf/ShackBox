/* XARA.BIN's base: apps/kit/app_kit.c as every app's, with a larger
 * FreeRTOS heap: the session's task has a 160 KB stack (xara.c STACK),
 * which the kit's own 160 KB heap would not hold; the rest, 144 KB, is for
 * the base's tasks. 16 KB less than it was: what listens before a call
 * (chan_tone.c, #308) took the RAM that the modem's 6.5 MiB needs. */
#define APP_KIT_HEAP (304 * 1024)
#include "app_kit.c"

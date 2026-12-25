/* XARA.BIN's base: apps/kit/app_kit.c as every app's, with a larger
 * FreeRTOS heap: the session's task has a 160 KB stack (xara.c STACK),
 * which the kit's own 160 KB heap would not hold. */
#define APP_KIT_HEAP (320 * 1024)
#include "app_kit.c"

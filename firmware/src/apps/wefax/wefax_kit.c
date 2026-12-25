/* WEFAX.BIN's base: apps/kit/app_kit.c as every app's, with a larger
 * FreeRTOS heap: its task's 160 KB stack (wefax_app.c's WEFAX_STACK) does
 * not fit in the kit's own 160 KB beside the kit's tasks. */
#define APP_KIT_HEAP (512 * 1024)
#include "app_kit.c"

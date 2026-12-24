/* MSK144.BIN's base: apps/kit/app_kit.c as every app's, with a larger
 * FreeRTOS heap: the decoders' task has a 160 KB stack (weak_app.c's
 * WEAK_STACK; MSK144's receiver is built on it the first time, about
 * 70 KB), which the kit's own 160 KB heap would not hold beside the
 * kit's tasks and the GPS's. */
#define APP_KIT_HEAP (512 * 1024)
#include "app_kit.c"

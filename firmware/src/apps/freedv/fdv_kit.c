/* FREEDV.BIN's base: apps/kit/app_kit.c as every app's, with a larger
 * FreeRTOS heap. codec2 (modes/fdv_port.c's malloc) takes its modem from
 * the heap: freedv_open() up to about 220 KB for 700D, and 700D's and
 * 700E's LDPC decoder a few blocks every frame; APP.BIN gave it 1 MB, as
 * here. The kit's own 160 KB would not do. */
#define APP_KIT_HEAP (1024 * 1024)
#include "app_kit.c"

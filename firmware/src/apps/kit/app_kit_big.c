/* The kit for an app that is a ShackBox page: app_kit.c as every app's, its
 * FreeRTOS heap 1 MB, as the page's lists, pictures and tasks took theirs
 * from ShackBox's, and the gui task's stack as ShackBox's (app/main.c): the
 * page was drawn on that one. Each link checks it (src/Makefile page_app,
 * tools/stack_depth.py). */
#define APP_KIT_HEAP (1024 * 1024)
#define APP_KIT_GUI_STACK 8192
#include "app_kit.c"

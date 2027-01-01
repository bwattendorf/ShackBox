/* LVGL 9.2 for the IC-705's programs: 480x272 RGB565, no C library,
 * FreeRTOS (one task makes every LVGL call). */
#ifndef LV_CONF_H
#define LV_CONF_H

#define LV_COLOR_DEPTH              16

/* LVGL's own allocator, string and printf: no C library needed */
#define LV_USE_STDLIB_MALLOC        LV_STDLIB_BUILTIN
#define LV_USE_STDLIB_STRING        LV_STDLIB_BUILTIN
#define LV_USE_STDLIB_SPRINTF       LV_STDLIB_BUILTIN
#define LV_MEM_SIZE                 (256 * 1024)

#define LV_USE_OS                   LV_OS_NONE

#define LV_DEF_REFR_PERIOD          33
#define LV_DPI_DEF                  130
#define LV_DRAW_BUF_ALIGN           4
#define LV_USE_DRAW_SW              1
#define LV_DRAW_SW_COMPLEX          1
/* the pixel formats drawn: into the screen's RGB565 and LVGL's ARGB8888
 * layers, from RGB565 pictures (the JPEGs come as RGB565, app/pic.c), A8
 * masks and HELL's L8 canvas (app/hell_ui.c, with AL88, which LVGL turns
 * L8 into when it transforms it); RGB565A8 as LVGL's default. No picture
 * or buffer is I1, RGB888 or XRGB8888: their blending, to and from, left
 * out. A picture in one of them would not be drawn: make it RGB565 first */
#define LV_DRAW_SW_SUPPORT_RGB565   1
#define LV_DRAW_SW_SUPPORT_RGB565A8 1
#define LV_DRAW_SW_SUPPORT_ARGB8888 1
#define LV_DRAW_SW_SUPPORT_A8       1
#define LV_DRAW_SW_SUPPORT_L8       1
#define LV_DRAW_SW_SUPPORT_AL88     1
#define LV_DRAW_SW_SUPPORT_I1       0
#define LV_DRAW_SW_SUPPORT_RGB888   0
#define LV_DRAW_SW_SUPPORT_XRGB8888 0

#define LV_USE_LOG                  0
#define LV_USE_ASSERT_NULL          1
#define LV_USE_ASSERT_MALLOC        1
/* a failed LVGL assert stops the program the FreeRTOS way: BOOT.BIN again */
#define LV_ASSERT_HANDLER_INCLUDE   "watchdog.h"
#define LV_ASSERT_HANDLER           rtos_recover("LVGL assert failed");

#define LV_FONT_MONTSERRAT_14       1
#define LV_FONT_MONTSERRAT_20       1
/* no Montserrat 28: the debugging start screen uses the UI's own bold
 * 28 (app/main.c, ui/fonts) */
#define LV_FONT_DEFAULT             &lv_font_montserrat_14

#define LV_USE_THEME_DEFAULT        1
#define LV_THEME_DEFAULT_DARK       1

#define LV_USE_FLOAT                0
#define LV_USE_MATRIX               0
#define LV_USE_FS_STDIO             0
/* TJpgDec (ChaN, its own permissive licence; in LVGL): MENU > DV > PICTURE
 * decodes JPEGs with it, from the card itself (app/pic.c), baseline only */
#define LV_USE_TJPGD                1
#define LV_USE_SYSMON               0
#define LV_USE_PROFILER             0
#define LV_BUILD_EXAMPLES           0
#define LV_USE_DEMO_WIDGETS         0

#endif

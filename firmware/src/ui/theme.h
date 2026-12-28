/* The look of the radio's screens: colours, fonts, the panel style
 * (theme.c). Every widget in src/ui takes its colours and fonts from here,
 * so the look changes in one place.
 *
 * The design is "D" (docs: ai repo ic-705/notes, the UI mock-ups): dark
 * blue-grey panels with a lighter top edge, cyan for what is on, amber for
 * what is being adjusted, green for the band and mode, red for limits. */
#ifndef UI_THEME_H
#define UI_THEME_H

#include <stdbool.h>
#include "lvgl.h"
#include "theme_set.h"

/* colours, 0xRRGGBB: the theme in use (theme_set.h, docs/THEMES.md),
 * Classic's values in the comments. Not constants: a table of them is
 * filled where it is used, not static. */
#define UI_BG0      (ui_th[UIR_BG0])        /* 0x06090E screen, bottom of its gradient */
#define UI_BG1      (ui_th[UIR_BG1])        /* 0x101620 screen, top */
#define UI_PANEL    (ui_th[UIR_PANEL])      /* 0x111721 panels */
#define UI_PANEL_HI (ui_th[UIR_PANEL_HI])   /* 0x1B2230 panels, top of their gradient */
#define UI_KEY      (ui_th[UIR_KEY])        /* 0x161E2A soft keys and tiles */
#define UI_KEY_HI   (ui_th[UIR_KEY_HI])     /* 0x222C3C */
#define UI_EDGE     (ui_th[UIR_EDGE])       /* 0x2C3A4C panel borders */
#define UI_EDGE_DIM (ui_th[UIR_EDGE_DIM])   /* 0x1E2632 borders of things that are off */
#define UI_FG       (ui_th[UIR_FG])         /* 0xECF0F5 text */
#define UI_DIM      (ui_th[UIR_DIM])        /* 0x788494 labels, secondary text */
#define UI_FAINT    (ui_th[UIR_FAINT])      /* 0x404A5A off, unavailable */
#define UI_CYAN     (ui_th[UIR_CYAN])       /* 0x40CEEC on, selected */
#define UI_AMBER    (ui_th[UIR_AMBER])      /* 0xFFB840 being adjusted; the Hz digits */
#define UI_GREEN    (ui_th[UIR_GREEN])      /* 0x60DC8C band and mode; good */
#define UI_RED      (ui_th[UIR_RED])        /* 0xF45048 over S9, the tuning marker, TX */
#define UI_VIOLET   (ui_th[UIR_VIOLET])     /* 0x9678FF data segments, data spots */
#define UI_SELECT   (ui_th[UIR_SELECT])     /* 0x0E6A80 a list's row picked, a choice on */
#define UI_UNSEL    (ui_th[UIR_UNSEL])      /* 0x1C2533 a choice not on */
#define UI_PRESSED  (ui_th[UIR_PRESSED])    /* 0x34445C a key while touched */
#define UI_POPUP    (ui_th[UIR_POPUP])      /* 0x121824 a popup's card */
#define UI_POPUP_HI (ui_th[UIR_POPUP_HI])   /* 0x1E2838 ... the top of its gradient */
#define UI_METER    (ui_th[UIR_METER])      /* 0x3C78DC the bar meters' segments */
#define UI_METER_DARK (ui_th[UIR_METER_DARK])   /* 0x283240 ... their unlit part */

/* fonts (src/ui/fonts, made by tools/mkfonts.sh from Montserrat) */
/* The text fonts are not const: a translation's card font (lang_font.h)
 * becomes their fallback at start, the one change ever made to them. */
extern lv_font_t ui_font_semi_10;       /* the bar meter's figures */
extern lv_font_t ui_font_semi_12;       /* the smallest: scales, captions, tags */
extern lv_font_t ui_font_semi_14;       /* secondary text */
extern lv_font_t ui_font_bold_16;       /* values, chips, tile names */
extern lv_font_t ui_font_bold_18;       /* titles */
extern lv_font_t ui_font_bold_28;       /* the caller's callsign on the call card */
extern const lv_font_t ui_font_call_46; /* ... on the DV dashboard: A-Z, 0-9, "/- ?" only */
LV_FONT_DECLARE(ui_font_freq_60)        /* digits and '.', all digits one width */
LV_FONT_DECLARE(ui_font_freq_36)

static inline lv_color_t ui_c(uint32_t rgb) { return lv_color_hex(rgb); }

/* A bare object: no theme styles, no scrolling, not clickable. Every
 * widget is built from these, so nothing of LVGL's default theme shows. */
lv_obj_t *ui_box(lv_obj_t *parent, int x, int y, int w, int h);
/* A label with the given font and colour (text copied) */
lv_obj_t *ui_text(lv_obj_t *parent, const lv_font_t *font, uint32_t colour, const char *text);
/* A panel: rounded, vertical gradient from @top to @fill, 1 px @edge */
void ui_panel_style(lv_obj_t *o, int radius, uint32_t fill, uint32_t top, uint32_t edge);
/* The screen's background gradient */
void ui_screen_style(lv_obj_t *scr);

/* Tiles: the buttons of the popups (modes, filters, MULTI items), the
 * soft keys and the mode and filter chips. Raised, as the stock keys: lit
 * from above (a gradient, a light line along the top that follows the
 * rounded corners), a dark edge. Text on any of them is white (UI_FG). */
enum ui_tile_look {
    UI_TILE_NORMAL,                     /* grey */
    UI_TILE_CYAN,                       /* the current choice: blue */
    UI_TILE_AMBER,                      /* being adjusted */
    UI_TILE_OFF,                        /* not available: flatter, darker */
};
#define UI_TILE_RADIUS (ui_th_radius)   /* the theme's tile_radius: Classic 7 */
/* The theme's tile_shape: raised as above (Classic), or flat: one colour
 * (the look's _top), no light line; the edge and pressed colour as raised */
void ui_tile_style(lv_obj_t *o, enum ui_tile_look look);

/* an lv_keyboard's letters, bold and larger than LVGL's own: a capital is
 * plainly one (W and w, O and o) */
void ui_keyboard_look(lv_obj_t *kb);

#endif

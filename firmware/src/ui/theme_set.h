/* The colour themes (theme_set.c, docs/THEMES.md): the screen's colours
 * by role, the built-in themes, a card theme's text (\SHACKBOX\THEMES\
 * NAME.THM) read and written, and the contrast every theme must keep.
 * No LVGL here: the host tests use it as it is (tests/test_themes.c).
 *
 * theme.h's UI_FG, UI_RED ... read the theme in use (ui_th); Classic,
 * the first, is the look the radio always had, colour for colour. */
#ifndef UI_THEME_SET_H
#define UI_THEME_SET_H

#include <stdint.h>

enum ui_role {
    UIR_BG0, UIR_BG1,                   /* the screen, bottom and top of its gradient */
    UIR_PANEL, UIR_PANEL_HI,            /* panels, and the top of theirs */
    UIR_KEY, UIR_KEY_HI,                /* keys and tiles drawn flat */
    UIR_EDGE, UIR_EDGE_DIM,             /* borders; of things that are off */
    UIR_FG, UIR_DIM, UIR_FAINT,         /* text; labels; off, unavailable */
    UIR_CYAN,                           /* accent: on, selected */
    UIR_AMBER,                          /* being adjusted; the Hz digits */
    UIR_GREEN,                          /* band and mode; good */
    UIR_RED,                            /* transmit, over S9, the tuning marker, limits */
    UIR_VIOLET,                         /* data segments, data spots */
    UIR_SELECT,                         /* a list's row picked, a choice that is on */
    UIR_UNSEL,                          /* a choice that is not */
    UIR_PRESSED,                        /* a key while touched */
    UIR_POPUP, UIR_POPUP_HI,            /* a popup's card, and the top of its gradient */
    /* the raised tiles (theme.h ui_tile_style), five colours a look */
    UIR_TILE,                           /* UI_TILE_NORMAL: top, bottom, light, edge, pressed */
    UIR_TILE_ON = UIR_TILE + 5,         /* UI_TILE_CYAN */
    UIR_TILE_ADJ = UIR_TILE_ON + 5,     /* UI_TILE_AMBER */
    UIR_TILE_OFF = UIR_TILE_ADJ + 5,    /* UI_TILE_OFF */
    UIR_METER = UIR_TILE_OFF + 5,       /* the bar meters' lit segments */
    UIR_METER_DARK,                     /* ... their unlit part */
    UIR_SCOPE_BG, UIR_SCOPE_FRAME, UIR_SCOPE_GRID,
    UIR_SCOPE_TRACE, UIR_SCOPE_TOP,     /* the sweep, its top pixel */
    UIR_SCOPE_PEAK,                     /* the peak hold */
    UI_ROLES
};
enum { UIT_TOP, UIT_BOTTOM, UIT_LIGHT, UIT_EDGE, UIT_PRESSED };   /* a tile look's five */

enum ui_wf { UI_WF_BLUE, UI_WF_AMBER, UI_WF_GREEN, UI_WF_GREY, UI_WF_N };   /* waterfall palettes */
#define UI_WF_RAINBOW UI_WF_N           /* ... one more, not a theme's: SCOPE SET's (scope_look.h) */

/* the tiles' shape (docs/THEMES.md "Tile style"): not colours, so not in
 * c[]; each with Classic's value as the default */
#define UI_TILE_RADIUS_CLASSIC 7        /* tile_radius: the tiles' corners, px */
#define UI_TILE_RADIUS_MAX     16       /* ... at most (a bigger value is a bad line) */
enum ui_shape { UI_SHAPE_RAISED, UI_SHAPE_FLAT, UI_SHAPE_N };  /* tile_shape: lit from above, or one colour */
enum ui_list { UI_LIST_LINES, UI_LIST_TILES, UI_LIST_N };      /* list_style: the menu lists' rows */

struct ui_theme {
    uint32_t c[UI_ROLES];               /* 0xRRGGBB a role */
    uint8_t wf;                         /* enum ui_wf */
    uint8_t radius;                     /* 0..UI_TILE_RADIUS_MAX */
    uint8_t shape;                      /* enum ui_shape */
    uint8_t list;                       /* enum ui_list */
};

/* the built-in themes, SET > Display > Theme's first choices (settings
 * byte 386: this number; anything past them reads Classic) */
enum { UI_THEME_CLASSIC, UI_THEME_NIGHT, UI_THEME_CONTRAST, UI_THEME_PHOSPHOR, UI_THEMES_BUILT_IN };
#define UI_THEME_CARD UI_THEMES_BUILT_IN    /* byte 386: the card's theme named in the settings */

extern const struct ui_theme ui_themes[UI_THEMES_BUILT_IN];
const char *ui_theme_key(int n);        /* "classic", "night" .. (the log; English) */

/* the theme in use: its colours (theme.h's UI_* read these) and its
 * waterfall; Classic until ui_theme_use() */
extern uint32_t ui_th[UI_ROLES];
extern uint8_t ui_th_wf;
extern uint8_t ui_th_radius, ui_th_shape, ui_th_list;  /* its tile style, always in range */
/* SDK: private */
void ui_theme_use(const struct ui_theme *t);
/* the theme in use, whole (the editor starts from it) */
void ui_theme_get(struct ui_theme *t);

/* a role's name in a .THM file ("text", "tx", "tile_on_top"); 0 past the end */
const char *ui_role_name(int role);
int ui_role_find(const char *name, int len);    /* -1 if none */
const char *ui_wf_name(int wf);         /* "blue" .. */
const char *ui_shape_name(int shape);   /* "raised", "flat" */
const char *ui_list_name(int list);     /* "lines", "tiles" */

/* a waterfall palette's stops: level 0..255 -> 0xRRGGBB, @n of them */
struct ui_wf_stop { uint8_t at; uint32_t c; };
const struct ui_wf_stop *ui_wf_stops(int wf, int *n);

/* ---- contrast (WCAG 2's ratio, in integers: the firmware has no floats
 * in the gui task). x100: 450 is 4.5 : 1. */
#define UI_MIN_TEXT_CONTRAST 450        /* the text on every background role */
#define UI_MIN_TX_CONTRAST   450        /* transmit's red on every background role */
#define UI_MIN_TX_APART      96         /* transmit's red and the text: |dR|+|dG|+|dB| at least */
uint32_t ui_luminance(uint32_t rgb);    /* 0..65535 */
int ui_contrast(uint32_t a, uint32_t b);    /* x100, >= 100 */
/* what ui_theme_check found and mended: */
#define UI_FIX_TEXT 1                   /* text, backgrounds: Classic's */
#define UI_FIX_TX   2                   /* transmit's red: Classic's */
/* @t made safe: the text readable, transmit unmistakable (the minimums
 * above) on each background role, else those roles Classic's (which
 * always pass); 0 if nothing changed, else UI_FIX_*. A waterfall or tile
 * style out of range is put back to Classic's without a UI_FIX_* */
int ui_theme_check(struct ui_theme *t);

/* ---- a .THM file: text, one "role=#RRGGBB" a line ("waterfall=amber",
 * "tile_radius=12", "tile_shape=flat", "list_style=tiles" too; a value out
 * of range is a bad line and Classic's stays), '#' lines comments,
 * blank lines skipped, CRLF or LF, a UTF-8 BOM skipped, spaces round
 * names and values dropped, names in any case.
 * Roles not named keep Classic's; unknown names are skipped (a later
 * version may add roles); anything else is a bad line, counted and its
 * first line number kept. Never reads past @len; allocates nothing. */
#define UI_THM_MAX      4096            /* a bigger file is not read */
#define UI_THM_LINE     96              /* a longer line is bad */
struct ui_thm_result {
    int set;                            /* roles given */
    int unknown;                        /* lines with a name not known (skipped) */
    int bad;                            /* bad lines */
    int first_bad;                      /* the first's line number, 1 up; 0 none */
    int fixed;                          /* UI_FIX_*: what ui_theme_check mended */
};
/* @text (@len bytes) into @t (Classic first, then the file's roles, then
 * ui_theme_check): 0, or -1 if not a theme at all (empty, too big, binary,
 * no role given), @t then Classic */
int ui_thm_parse(const char *text, int len, struct ui_theme *t, struct ui_thm_result *r);
/* @t as a .THM's text into @out (@size, NUL-ended): its length, -1 if it
 * does not fit (UI_THM_MAX always does) */
int ui_thm_write(const struct ui_theme *t, const char *title, char *out, int size);

/* SDK: public */
#endif

/* MENU > CW > MORSE: see morse_ui.h. The screen only: what it does
 * is morse_run.c's. Never keys the radio. */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "dig_ui.h"
#include "lang.h"
#include "menu_ui.h"
#include "morse_play.h"
#include "morse_run.h"
#include "morse_ui.h"
#include "popup.h"
#include "shackbox_morse.h"
#include "theme.h"

#define LW      (DIG_UI_KEYS_X - 8)     /* the left part's width */
#define TAB_W   63                      /* six tabs in the left part */
#define TAB_H   26
#define ROW_H   22
#define ROWS    5                       /* SET's rows seen at once */
#define TOUCH_H 46
#define GAME_SLOTS 8
#define M morse_run

enum { K_A, K_B, K_C, K_N };

static struct {
    lv_obj_t *root, *tab[MR_VIEWS], *info, *text, *keyed, *note;
    lv_obj_t *key[K_N], *key_name[K_N], *key_val[K_N];
    lv_obj_t *dit, *dah, *straight, *game_area, *letter[GAME_SLOTS], *ground;
    lv_obj_t *row[ROWS], *row_name[ROWS], *row_val[ROWS];
    void (*exit)(void);
    int game_w, game_h;
    int built, view_shown, sel, first, straight_shown, touch;
    char last_info[96], last_text[MR_BOOK_TEXT > MR_SHOWN ? MR_BOOK_TEXT : MR_SHOWN + 1], last_keyed[MR_KEYED + 1], last_note[MR_NOTE];
} u;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* @l's text, only when it changed (LVGL redraws a label on each set) */
static void set_text(lv_obj_t *l, char *last, int size, const char *t)
{
    if (!strcmp(last, t))
        return;
    lv_snprintf(last, size, "%s", t);
    lv_label_set_text(l, t);
}

static void shown(lv_obj_t *o, int on)
{
    if (!o)
        return;
    if (on)
        lv_obj_clear_flag(o, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

/* ------------------------------------------------------------ touches */

static void on_tab(lv_event_t *e)
{
    morse_run_view((int)(intptr_t)lv_event_get_user_data(e));
}

static void set_adjust(int dir)
{
    int r = morse_run_adjust(u.sel, dir);

    if (r == -3)
        lv_snprintf(M.note, sizeof M.note, "%s", tr(STR_MORSE_SET_CONFLICT)), M.note_id = 0;
}

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    switch (M.view) {
    case MR_SET:
        if (k == K_A || k == K_B)
            set_adjust(k == K_A ? 1 : -1);
        break;
    case MR_KOCH:
        if (k == K_A)
            M.running ? morse_run_stop() : morse_run_start(now_ms());
        else
            morse_run_koch(k == K_B ? 1 : -1);
        break;
    case MR_BOOK:
        if (k == K_A)
            M.running ? morse_run_stop() : morse_run_start(now_ms());
        else if (k == K_B)
            morse_run_book_back();
        else
            morse_run_book_next();
        break;
    default:
        if (k == K_A)
            M.running ? morse_run_stop() : morse_run_start(now_ms());
        else if (k == K_B && M.view != MR_GAME)
            morse_run_kind_next();
        else if (k == K_C && M.view != MR_GAME)
            morse_run_file_next();
        break;
    }
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.exit)
        u.exit();
}

/* the touch keys: held down as long as touched */
static void on_touch(lv_event_t *e)
{
    int bit = (int)(intptr_t)lv_event_get_user_data(e);
    lv_event_code_t c = lv_event_get_code(e);

    if (c == LV_EVENT_PRESSED)
        u.touch |= bit;
    else if (c == LV_EVENT_RELEASED || c == LV_EVENT_PRESS_LOST)
        u.touch &= ~bit;
    morse_play_touch(u.touch);
}

static void on_row(lv_event_t *e)
{
    u.sel = u.first + (int)(intptr_t)lv_event_get_user_data(e);
}

/* ------------------------------------------------------------ building */

static lv_obj_t *label(lv_obj_t *parent, int x, int y, int w, const lv_font_t *f, uint32_t colour, int wrap)
{
    lv_obj_t *l = ui_text(parent, f, colour, "");

    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, wrap ? LV_LABEL_LONG_WRAP : LV_LABEL_LONG_CLIP);
    return l;
}

static lv_obj_t *button(int x, int y, int w, int h, lv_event_cb_t cb, int data, const char *name)
{
    lv_obj_t *b = ui_box(u.root, x, y, w, h), *l;

    ui_tile_style(b, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(b, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, (void *)(intptr_t)data);
    if (name) {
        l = ui_text(b, &ui_font_bold_16, UI_FG, name);
        lv_obj_center(l);
    }
    return b;
}

static lv_obj_t *touch_key(int x, int y, int w, int bit, const char *name)
{
    lv_obj_t *b = ui_box(u.root, x, y, w, TOUCH_H), *l;

    ui_tile_style(b, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(b, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(b, on_touch, LV_EVENT_PRESSED, (void *)(intptr_t)bit);
    lv_obj_add_event_cb(b, on_touch, LV_EVENT_RELEASED, (void *)(intptr_t)bit);
    lv_obj_add_event_cb(b, on_touch, LV_EVENT_PRESS_LOST, (void *)(intptr_t)bit);
    l = ui_text(b, &ui_font_bold_18, UI_FG, name);
    lv_obj_center(l);
    return b;
}

void morse_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    static const uint16_t tabs[MR_VIEWS] = {
        STR_MORSE_TAB_GEN, STR_MORSE_TAB_ECHO, STR_MORSE_TAB_KOCH, STR_MORSE_TAB_GAME, STR_MORSE_TAB_BOOK,
        STR_MORSE_TAB_SET,
    };
    int h = (int)lv_obj_get_style_height(root, LV_PART_MAIN);     /* the page, below the status bar */
    int y0 = top + TAB_H + 6, ty = h - 6 - TOUCH_H;

    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.view_shown = -1;
    u.straight_shown = -1;
    for (int i = 0; i < MR_VIEWS; i++)
        u.tab[i] = button(2 + i * (TAB_W + 4), top + 2, TAB_W, TAB_H, on_tab, i, tr_id(tabs[i]));
    u.info = label(root, 6, y0, LW - 8, &ui_font_bold_16, UI_FG, 0);
    u.text = label(root, 6, y0 + 22, LW - 8, &ui_font_semi_14, UI_CYAN, 1);
    lv_obj_set_height(u.text, 4 * 18);   /* (BOOK: taller, morse_ui_update) */
    u.keyed = label(root, 6, y0 + 22 + 4 * 18 + 2, LW - 8, &ui_font_semi_14, UI_AMBER, 0);
    u.note = label(root, 6, ty - 22, LW - 8, &ui_font_semi_12, UI_DIM, 0);
    /* GAME: the letters fall in this box, from its top to the ground */
    u.game_w = LW;
    u.game_h = ty - 26 - (y0 + 22);
    u.game_area = ui_box(root, 2, y0 + 22, u.game_w, u.game_h);
    ui_panel_style(u.game_area, 4, 0x101820, 0x101820, 0x2C3A4C);
    for (int i = 0; i < GAME_SLOTS; i++)
        u.letter[i] = ui_text(u.game_area, &ui_font_bold_18, UI_GREEN, "");
    u.ground = ui_box(u.game_area, 0, u.game_h - 4, u.game_w, 2);
    ui_panel_style(u.ground, 0, 0xF45048, 0xF45048, 0xF45048);
    /* SET: the rows */
    for (int i = 0; i < ROWS; i++) {
        u.row[i] = ui_box(root, 2, y0 + i * ROW_H, LW, ROW_H - 2);
        ui_panel_style(u.row[i], 3, 0x18222E, 0x18222E, 0x18222E);
        lv_obj_add_flag(u.row[i], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(u.row[i], on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        u.row_name[i] = label(u.row[i], 6, 2, LW / 2 - 8, &ui_font_semi_14, UI_FG, 0);
        u.row_val[i] = label(u.row[i], LW / 2, 2, LW / 2 - 8, &ui_font_bold_16, UI_CYAN, 0);
    }
    /* the touch keys: DIT and DAH, or one KEY for a straight key */
    u.dit = touch_key(2, ty, LW / 2 - 3, 1, tr(STR_MORSE_DIT));
    u.dah = touch_key(LW / 2 + 3, ty, LW / 2 - 3, 2, tr(STR_MORSE_DAH));
    u.straight = touch_key(2, ty, LW, 1, tr(STR_MORSE_KEY));
    for (int k = 0; k < K_N; k++) {
        static const int ys[K_N] = { 4, 48, 86 }, hs[K_N] = { 40, 34, 34 };

        u.key[k] = ui_box(root, DIG_UI_KEYS_X, top + ys[k], DIG_UI_KEY_W, hs[k]);
        ui_tile_style(u.key[k], UI_TILE_NORMAL);
        lv_obj_set_style_bg_color(u.key[k], ui_c(0x34445C), LV_STATE_PRESSED);
        lv_obj_add_flag(u.key[k], LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(u.key[k], on_key, LV_EVENT_CLICKED, (void *)(intptr_t)k);
        u.key_name[k] = ui_text(u.key[k], &ui_font_bold_16, UI_FG, "");
        lv_obj_align(u.key_name[k], LV_ALIGN_TOP_MID, 0, k ? 1 : 3);
        u.key_val[k] = ui_text(u.key[k], &ui_font_semi_12, UI_CYAN, "");
        lv_obj_set_width(u.key_val[k], DIG_UI_KEY_W - 4);
        lv_label_set_long_mode(u.key_val[k], LV_LABEL_LONG_CLIP);
        lv_obj_set_style_text_align(u.key_val[k], LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_align(u.key_val[k], LV_ALIGN_BOTTOM_MID, 0, -1);
    }
    ui_return_icon(button(DIG_UI_KEYS_X, h - 6 - UI_POPUP_RETURN_H, DIG_UI_KEY_W, UI_POPUP_RETURN_H,
                          on_return, 0, 0));
    u.built = 1;
    morse_run_open(now_ms());
    morse_ui_update();
}

/* ------------------------------------------------------------ drawing */

static void key_text(int k, const char *name, const char *val)
{
    shown(u.key[k], name != 0);
    lv_label_set_text(u.key_name[k], name ? name : "");
    lv_label_set_text(u.key_val[k], val ? val : "");
}

static void draw_keys(void)
{
    const char *start = M.running ? tr(STR_MORSE_STOP) : tr(STR_MORSE_START);
    char kind[24];

    lv_snprintf(kind, sizeof kind, "%s", tr_id(morse_run_kind_name(M.kind)));
    switch (M.view) {
    case MR_SET:
        key_text(K_A, "+", 0);
        key_text(K_B, "-", 0);
        key_text(K_C, 0, 0);
        break;
    case MR_KOCH:
        key_text(K_A, start, 0);
        key_text(K_B, tr(STR_MORSE_LESSON), "+");
        key_text(K_C, tr(STR_MORSE_LESSON), "-");
        break;
    case MR_GAME:
        key_text(K_A, start, 0);
        key_text(K_B, 0, 0);
        key_text(K_C, 0, 0);
        break;
    case MR_BOOK:
        key_text(K_A, M.running ? tr(STR_MORSE_PAUSE) : tr(STR_MORSE_PLAY), 0);
        key_text(K_B, tr(STR_MORSE_BACK), 0);
        key_text(K_C, tr(STR_MORSE_BOOK), M.b_name[0] ? M.b_name : "-");
        break;
    default:
        key_text(K_A, start, 0);
        key_text(K_B, tr(STR_MORSE_KIND), kind);
        key_text(K_C, tr(STR_MORSE_FILE), M.file_name[0] ? M.file_name : "-");
        break;
    }
}

static void draw_set(void)
{
    char t[32];

    if (u.sel < 0)
        u.sel = 0;
    if (u.sel >= MR_SET_ROWS)
        u.sel = MR_SET_ROWS - 1;
    if (u.sel < u.first)
        u.first = u.sel;
    if (u.sel >= u.first + ROWS)
        u.first = u.sel - ROWS + 1;
    for (int i = 0; i < ROWS; i++) {
        int r = u.first + i;

        shown(u.row[i], r < MR_SET_ROWS);
        if (r >= MR_SET_ROWS)
            continue;
        lv_label_set_text(u.row_name[i], tr_id(morse_run_row_name(r)));
        morse_run_value_text(r, t, sizeof t);
        lv_label_set_text(u.row_val[i], t);
        lv_obj_set_style_text_color(u.row_val[i], ui_c(r == u.sel ? UI_AMBER : UI_CYAN), 0);
        lv_obj_set_style_bg_color(u.row[i], ui_c(r == u.sel ? 0x2A3C52 : 0x18222E), 0);
    }
}

static void draw_game(void)
{
    int w = u.game_w - 24, h = u.game_h - 28;

    for (int i = 0; i < GAME_SLOTS; i++) {
        char t[16];
        int x = 0, y = 0;

        if (sbx_morse_game_letter(i, t, sizeof t, &x, &y) != 1) {
            shown(u.letter[i], 0);
            continue;
        }
        lv_label_set_text(u.letter[i], t);
        lv_obj_set_pos(u.letter[i], 4 + (int)((long)w * x / 1000), (int)((long)h * y / 1000));
        lv_obj_set_style_text_color(u.letter[i], ui_c(y > 800 ? UI_RED : y > 500 ? UI_AMBER : UI_GREEN), 0);
        shown(u.letter[i], 1);
    }
}

static void draw_info(char *t, int size)
{
    int wpm = sbx_morse_get(SBX_MORSE_WPM), cw = sbx_morse_get(SBX_MORSE_CHAR_WPM), lesson;
    char c[12];

    switch (M.view) {
    case MR_GEN:
        if (cw > wpm)
            lv_snprintf(t, size, tr(STR_MORSE_INFO_FARNS), tr_id(morse_run_kind_name(M.kind)), wpm, cw);
        else
            lv_snprintf(t, size, tr(STR_MORSE_INFO_GEN), tr_id(morse_run_kind_name(M.kind)), wpm);
        break;
    case MR_ECHO:
        lv_snprintf(t, size, tr(STR_MORSE_INFO_ECHO), M.e_wpm > 0 ? M.e_wpm : wpm, M.e_right, M.e_asked);
        break;
    case MR_KOCH:
        lesson = sbx_morse_get(SBX_MORSE_KOCH_LESSON);
        if (sbx_morse_koch_new(lesson, c, sizeof c) < 0)
            c[0] = 0;
        lv_snprintf(t, size, tr(STR_MORSE_INFO_KOCH), lesson, c, sbx_morse_koch_level());
        break;
    case MR_GAME:
        lv_snprintf(t, size, tr(STR_MORSE_INFO_GAME), M.g_score, M.g_lives, M.g_level,
                    sbx_morse_best(SBX_MORSE_BEST_FALLING));
        break;
    case MR_BOOK:
        lv_snprintf(t, size, tr(STR_MORSE_INFO_BOOK), M.b_name[0] ? M.b_name : "-", M.b_chapter, wpm);
        break;
    default:
        lv_snprintf(t, size, "%s", tr(STR_MORSE_SET_HINT));
        break;
    }
}

/* KOCH, not running: the characters learned so far */
static void koch_chars(char *t, int size)
{
    uint64_t mask = sbx_morse_koch_mask(sbx_morse_get(SBX_MORSE_KOCH_LESSON));
    int n = lv_snprintf(t, size, "%s ", tr(STR_MORSE_LEARNED));

    for (int i = 0; i < sbx_morse_chars() && i < 64 && n < size - 8; i++) {
        char c[12];

        if ((mask >> i & 1) && sbx_morse_char(i, c, sizeof c) > 0)
            n += lv_snprintf(t + n, size - n, "%s ", c);
    }
}

void morse_ui_update(void)
{
    char t[MR_BOOK_TEXT > MR_SHOWN ? MR_BOOK_TEXT : MR_SHOWN + 1];
    int v, straight;

    if (!u.built)
        return;
    morse_run_poll(now_ms());
    if (!morse_run_ready()) {           /* no memory for the trainer: only the note, why */
        if (u.view_shown != -2) {
            u.view_shown = -2;
            for (int i = 0; i < ROWS; i++)
                shown(u.row[i], 0);
            shown(u.game_area, 0);
            shown(u.text, 0);
            shown(u.keyed, 0);
            shown(u.info, 0);
            shown(u.dit, 0);
            shown(u.dah, 0);
            shown(u.straight, 0);
            for (int k = 0; k < K_N; k++)
                key_text(k, 0, 0);
        }
        set_text(u.note, u.last_note, sizeof u.last_note, tr(STR_MORSE_NO_ROOM));
        return;
    }
    v = M.view;
    if (v != u.view_shown) {
        u.view_shown = v;
        for (int i = 0; i < MR_VIEWS; i++)
            ui_tile_style(u.tab[i], i == v ? UI_TILE_CYAN : UI_TILE_NORMAL);
        for (int i = 0; i < ROWS; i++)
            shown(u.row[i], v == MR_SET);
        shown(u.game_area, v == MR_GAME);
        shown(u.text, v != MR_SET && v != MR_GAME);
        shown(u.keyed, v != MR_SET && v != MR_BOOK);   /* (a book is listened to, not keyed) */
        shown(u.info, v != MR_SET);
        lv_obj_set_height(u.text, (v == MR_BOOK ? 5 : 4) * 18);    /* a sentence up to 200 characters */
        u.straight_shown = -1;
    }
    straight = sbx_morse_get(SBX_MORSE_KEYER_MODE) == 4;
    if (straight != u.straight_shown || v == MR_SET || v == MR_BOOK) {
        u.straight_shown = v == MR_SET || v == MR_BOOK ? -1 : straight;
        shown(u.dit, v != MR_SET && v != MR_BOOK && !straight);
        shown(u.dah, v != MR_SET && v != MR_BOOK && !straight);
        shown(u.straight, v != MR_SET && v != MR_BOOK && straight);
    }
    draw_keys();
    if (v == MR_SET) {
        draw_set();
    } else {
        draw_info(t, sizeof t);
        set_text(u.info, u.last_info, sizeof u.last_info, t);
        if (v == MR_KOCH && !M.running)
            koch_chars(t, sizeof t);
        else if (v == MR_BOOK)
            lv_snprintf(t, sizeof t, "%s", M.b_name[0] ? M.b_text : tr(STR_MORSE_BOOK_PICK));
        else if (v == MR_ECHO)
            lv_snprintf(t, sizeof t, "%s", M.e_last == 1 ? tr(STR_MORSE_ECHO_RIGHT) :
                        M.e_last == 0 ? tr(STR_MORSE_ECHO_AGAIN) : M.e_last == 2 ? M.item : "");
        else
            lv_snprintf(t, sizeof t, "%s", M.shown);
        set_text(u.text, u.last_text, sizeof u.last_text, t);
        lv_snprintf(t, sizeof t, "%s %s", tr(STR_MORSE_KEYED), M.keyed);
        set_text(u.keyed, u.last_keyed, sizeof u.last_keyed, t);
        if (v == MR_GAME)
            draw_game();
    }
    set_text(u.note, u.last_note, sizeof u.last_note, M.note_id ? tr_id(M.note_id) : M.note);
}

void morse_ui_setup(void)
{
    if (u.built)
        morse_run_view(MR_SET);
}

void morse_ui_dial(int counts)
{
    static int acc;                     /* counts not yet a detent (4 a detent) */
    int steps, dir;

    acc += counts;
    steps = acc / 4;
    acc -= steps * 4;
    dir = steps > 0 ? 1 : steps < 0 ? -1 : 0;

    for (int i = 0; dir && i < (steps < 0 ? -steps : steps) && i < 10; i++) {
        if (M.view == MR_SET)
            set_adjust(dir);
        else if (M.view == MR_KOCH)
            morse_run_koch(dir);
    }
}

void morse_ui_closed(void)
{
    if (!u.built)
        return;
    u.built = 0;
    u.root = 0;
    u.touch = 0;
    morse_play_touch(0);
    morse_run_close(now_ms());
}

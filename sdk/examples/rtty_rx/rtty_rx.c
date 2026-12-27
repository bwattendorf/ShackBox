/* RTTYRX: a receiver. The radio's audio goes to a decoder of the ShackBox
 * library (shackbox_rtty.h: RTTY, 45.45 baud, 170 Hz shift) and its text
 * goes to the screen. Tune with MAIN until the two tones are at 2125 and
 * 2295 Hz (LSB); NORMAL/REVERSE for a station that is the other way round.
 *
 * What to learn here: the decoder runs beside the page.
 *   start(), push(), turn()   the decoder's: kit_listen.h calls them on a
 *                             task of the kit's. They never touch the screen
 *   build(), update() ...     the page's
 *   kit_lock(), kit_unlock()  round what both of them use, for a moment */
#include "app_kit.h"
#include "kit_listen.h"
#include "kit_page.h"
#include "kit_radio.h"
#include "lib.h"
#include "popup.h"
#include "remote.h"
#include "shackbox_rtty.h"
#include "theme.h"

#define MARK_HZ  2125
#define SHIFT_HZ 170
#define TEXT_MAX 480                    /* characters kept: about what the screen shows */

/* what the decoder heard; both sides use it, so only between kit_lock and kit_unlock */
static char heard[TEXT_MAX + 1];
static int heard_n;
static unsigned heard_seq;              /* goes up when heard[] changed */

static volatile int reverse, signal_on;
static unsigned long total;

/* ------------------------------------------------ the decoder's side */

static int start(void)
{
    return sbx_rtty_rx_init(8000, 0, MARK_HZ, SHIFT_HZ, reverse);
}

static void push(const int16_t *x, int n)
{
    sbx_rtty_rx_push(x, n);
}

static void turn(void)
{
    char t[64];
    int n = sbx_rtty_rx_read(t, (int)sizeof t);

    signal_on = sbx_rtty_rx_signal();
    if (n <= 0)
        return;
    kit_lock();
    for (int i = 0; i < n; i++) {
        char c = t[i];

        if (c == '\r' || c == 0 || (c == '\n' && heard_n && heard[heard_n - 1] == '\n'))
            continue;                   /* CR LF is one new line; no empty lines */
        if (c != '\n' && (c < ' ' || c > '~'))
            continue;
        if (heard_n == TEXT_MAX) {      /* full: the oldest quarter goes */
            memmove(heard, heard + TEXT_MAX / 4, TEXT_MAX - TEXT_MAX / 4);
            heard_n -= TEXT_MAX / 4;
        }
        heard[heard_n++] = c;
        total++;
    }
    heard[heard_n] = 0;
    heard_seq++;
    kit_unlock();
}

static const struct kit_listener listener = { .rate = 8000, .start = start, .push = push, .turn = turn };

/* --------------------------------------------------- the page's side */

enum { WAY, CLEAR, LEAVE };

static struct {
    lv_obj_t *top, *text, *way;
    void (*exit)(void);
    unsigned seq;
} ui;

static void show_way(void)
{
    lv_label_set_text(ui.way, reverse ? "REVERSE" : "NORMAL");
}

static void on_key(lv_event_t *e)
{
    int n = (int)(intptr_t)lv_event_get_user_data(e);

    if (n == WAY) {
        reverse = !reverse;
        kit_listen(&listener);          /* asked again: the decoder starts anew */
        show_way();
    } else if (n == CLEAR) {
        kit_lock();
        heard_n = 0;
        heard[0] = 0;
        heard_seq++;
        kit_unlock();
    } else {
        ui.exit();
    }
}

static lv_obj_t *key(lv_obj_t *root, int n, int x, int w, const char *text)
{
    lv_obj_t *k = ui_box(root, x, UI_PAGE_RETURN_Y, w, UI_POPUP_RETURN_H), *t = 0;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)n);
    if (text)
        lv_obj_center(t = ui_text(k, &ui_font_bold_16, UI_FG, text));
    else
        ui_return_icon(k);
    return t;
}

static void build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *box;

    ui.exit = exit;
    ui.seq = heard_seq - 1;
    ui.top = ui_text(root, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(ui.top, 10, top + 6);
    box = ui_box(root, 6, top + 28, LV_HOR_RES - 12, UI_PAGE_RETURN_Y - top - 34);
    ui_panel_style(box, 6, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    ui.text = ui_text(box, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_width(ui.text, LV_HOR_RES - 28);
    lv_label_set_long_mode(ui.text, LV_LABEL_LONG_WRAP);
    lv_obj_align(ui.text, LV_ALIGN_BOTTOM_LEFT, 8, -4);     /* the newest line at the bottom */
    ui.way = key(root, WAY, 6, 110, "");
    show_way();
    key(root, CLEAR, 122, 90, "CLEAR");
    key(root, LEAVE, LV_HOR_RES - 70, 64, 0);
    kit_listen(&listener);
}

static void update(void)
{
    static char t[TEXT_MAX + 1];        /* static: the stack is small */
    static const char *const how[] = { "OFF", "WAITING", "LISTENING", "NO AUDIO" };
    struct kit_rx rx;
    char line[80];

    kit_rx_get(KIT_RX_MAIN, &rx);
    format(line, sizeof line, "%u.%02u kHz %s   %s", (unsigned)(rx.hz / 1000), (unsigned)(rx.hz % 1000 / 10),
           kit_mode_name(rx.mode), signal_on ? "SIGNAL" : how[kit_listen_state()]);
    if (strcmp(line, lv_label_get_text(ui.top)))
        lv_label_set_text(ui.top, line);
    if (ui.seq == heard_seq)
        return;
    kit_lock();                         /* a copy, quickly; drawn after */
    memcpy(t, heard, (uint32_t)heard_n + 1);
    ui.seq = heard_seq;
    kit_unlock();
    lv_label_set_text(ui.text, t);
}

static void closed(void)
{
    kit_listen_stop();
}

/* MAIN tunes, 10 Hz a step */
static void main_dial(int steps)
{
    struct kit_rx rx;

    if (!kit_rx_get(KIT_RX_MAIN, &rx) && rx.up)
        kit_rx_tune(KIT_RX_MAIN, rx.hz + (uint32_t)(steps * 10), KIT_MODE_KEEP);
}

static const struct kit_page page = {
    .build = build, .update = update, .closed = closed, .main_dial = main_dial,
};

static int cmd_rttyrx(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    say("RTTYRX: %lu characters, %lu samples lost\n%s\n", total, (unsigned long)kit_listen_lost(), heard);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "rttyrx", "", 0, "RTTYRX: the text it heard", cmd_rttyrx },
};

const struct app_def app_def = {
    .name = "RTTYRX",
    .commands = commands,
    .n_commands = 1,
    .keep_tune = 1,                     /* ShackBox comes back on the frequency tuned here */
    .shell = &kit_page_shell,
    .page = &page,
};

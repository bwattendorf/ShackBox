/* TEMPLATE.BIN: the smallest whole app, to copy (docs/MAKE_AN_APP.md). One
 * page: the frequency, the S-meter, how loud the receive audio is, and an
 * EXIT key. Receive only: there is nothing here that could transmit, and
 * tests/test_template.c checks that the transmit gate is never asked.
 *
 * To make an app of your own: copy this folder, rename it, put your work
 * in level.c's place, and copy TEMPLATE's lines in apps/pages.mk. It is
 * built by the tests so that it always works, and is not on the card a
 * release makes. */
#include "app_kit.h"
#include "kit_page.h"
#include "kit_radio.h"
#include "level.h"
#include "popup.h"
#include "remote.h"
#include "theme.h"

#define TEXT_X  10
#define BAR_W   380
#define KEY_W   64
#define KEY_X   (LV_HOR_RES - KEY_W - 6)

static struct {
    lv_obj_t *freq, *meter, *level, *bar;
    void (*exit)(void);
    int shown;
} u;

static void on_exit(lv_event_t *e)
{
    (void)e;
    u.exit();                           /* the page closed, then back to ShackBox */
}

/* the gui task: the page made, under its title bar (@top high) */
static void build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *box, *key;

    u.exit = exit;
    u.shown = LEVEL_NONE - 1;
    u.freq = ui_text(root, &ui_font_bold_16, UI_FG, "");
    lv_obj_set_pos(u.freq, TEXT_X, top + 12);
    u.meter = ui_text(root, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(u.meter, TEXT_X, top + 40);
    u.level = ui_text(root, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(u.level, TEXT_X, top + 80);
    box = ui_box(root, TEXT_X, top + 104, BAR_W, 20);
    ui_tile_style(box, UI_TILE_NORMAL);
    u.bar = ui_box(box, 0, 0, 0, 20);
    lv_obj_set_style_bg_opa(u.bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(u.bar, ui_c(UI_CYAN), 0);

    key = ui_box(root, KEY_X, UI_PAGE_RETURN_Y, KEY_W, UI_POPUP_RETURN_H);
    ui_tile_style(key, UI_TILE_NORMAL);
    lv_obj_add_flag(key, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(key, on_exit, LV_EVENT_CLICKED, 0);
    ui_return_icon(key);

    level_reset();
    kit_rx_audio(KIT_RX_MAIN, level_sample);    /* the main receiver's audio, until closed() */
}

/* the gui task, often: what changed */
static void update(void)
{
    struct kit_rx rx;
    char t[64];
    int db = level_db();

    kit_rx_get(KIT_RX_MAIN, &rx);
    lv_snprintf(t, sizeof t, "%lu.%03lu.%02lu MHz  %s", (unsigned long)(rx.hz / 1000000u),
                (unsigned long)(rx.hz / 1000u % 1000u), (unsigned long)(rx.hz % 1000u / 10u), kit_mode_name(rx.mode));
    lv_label_set_text(u.freq, t);
    if (rx.s_db == KIT_S_NONE)
        lv_snprintf(t, sizeof t, "S-meter: no reading");
    else
        lv_snprintf(t, sizeof t, "S-meter: S9 %+d dB", rx.s_db);
    lv_label_set_text(u.meter, t);
    if (db == u.shown)
        return;
    u.shown = db;
    if (db == LEVEL_NONE)
        lv_snprintf(t, sizeof t, "Audio: waiting");
    else
        lv_snprintf(t, sizeof t, "Audio: %d dB", db);
    lv_label_set_text(u.level, t);
    lv_obj_set_width(u.bar, db <= -96 ? 0 : BAR_W * (db + 96) / 96);
}

/* the gui task: the page is gone, its work stopped */
static void closed(void)
{
    kit_rx_audio(KIT_RX_MAIN, 0);
}

/* MAIN tunes, 100 Hz a step */
static void main_dial(int steps)
{
    struct kit_rx rx;

    if (!kit_rx_get(KIT_RX_MAIN, &rx) && rx.up)
        kit_rx_tune(KIT_RX_MAIN, rx.hz + (uint32_t)(steps * 100), KIT_MODE_KEEP);   /* refused off the bands: stays */
}

static const struct kit_page page = {
    .build = build,
    .update = update,
    .closed = closed,
    .main_dial = main_dial,
};

/* a word on the USB console: "template" */
static int cmd_template(int argc, char **argv)
{
    (void)argv;
    if (argc)
        return CMD_USAGE;
    say("TEMPLATE: audio %d dB, %lu samples heard; nothing is sent\n", level_db(), (unsigned long)level_samples());
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "template", "", 0, "TEMPLATE: the audio's level (receive only)", cmd_template },
};

const struct app_def app_def = {
    .name = "TEMPLATE",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .keep_tune = 1,                     /* ShackBox comes back where this left the radio */
    .shell = &kit_page_shell,
    .page = &page,
};

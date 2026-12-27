/* COUNTER: a page with touch keys and the dials. Touch -, + or RESET, or
 * turn MAIN. MULTI chooses how much a step is; pushing MULTI is RESET.
 *
 * What to learn here: the kit calls your page, you never wait.
 *   build()      makes the page, once
 *   update()     runs many times a second: show what changed
 *   main_dial(), multi(), push()   the dials */
#include "app_kit.h"
#include "kit_page.h"
#include "lib.h"
#include "popup.h"
#include "remote.h"
#include "theme.h"

enum { LESS, RESET, MORE, LEAVE };      /* the touch keys */

static const int steps[] = { 1, 10, 100 };
#define STEPS     ((int)(sizeof steps / sizeof steps[0]))
#define COUNT_MAX 99999

static int count, step;                 /* step: which of steps[] */

static struct {
    lv_obj_t *number, *size;
    void (*exit)(void);
    int count, step;                    /* what the screen shows now */
} ui;

static void add(int n)
{
    count += n;
    if (count > COUNT_MAX)
        count = COUNT_MAX;
    if (count < 0)
        count = 0;
}

/* a touch key was pressed; its number came with it */
static void on_key(lv_event_t *e)
{
    int n = (int)(intptr_t)lv_event_get_user_data(e);

    if (n == LESS)
        add(-steps[step]);
    else if (n == MORE)
        add(steps[step]);
    else if (n == RESET)
        count = 0;
    else
        ui.exit();                      /* the page is gone after this: use nothing of it */
}

static void key(lv_obj_t *root, int n, int x, int y, int w, int h, const char *text)
{
    lv_obj_t *k = ui_box(root, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)n);
    if (text)
        lv_obj_center(ui_text(k, &ui_font_bold_18, UI_FG, text));
    else
        ui_return_icon(k);
}

/* the page is made. @root is ours; the title bar takes its first @top lines */
static void build(lv_obj_t *root, int top, void (*exit)(void))
{
    ui.exit = exit;
    ui.count = ui.step = -1;            /* nothing shown yet: update() writes it */
    ui.number = ui_text(root, &ui_font_freq_60, UI_CYAN, "0");
    lv_obj_align(ui.number, LV_ALIGN_TOP_MID, 0, top + 14);
    key(root, LESS, 20, top + 90, 130, 56, "-");
    key(root, RESET, 175, top + 90, 130, 56, "RESET");
    key(root, MORE, 330, top + 90, 130, 56, "+");
    ui.size = ui_text(root, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(ui.size, 20, top + 176);
    key(root, LEAVE, LV_HOR_RES - 70, UI_PAGE_RETURN_Y, 64, UI_POPUP_RETURN_H, 0);
}

static void update(void)
{
    char t[40];

    if (ui.count != count) {            /* only when it changed: drawing takes time */
        ui.count = count;
        format(t, sizeof t, "%d", count);
        lv_label_set_text(ui.number, t);
    }
    if (ui.step != step) {
        ui.step = step;
        format(t, sizeof t, "MAIN counts, MULTI: step %d", steps[step]);
        lv_label_set_text(ui.size, t);
    }
}

static void main_dial(int turned)
{
    add(turned * steps[step]);
}

static void multi(int turned)
{
    step += turned > 0 ? 1 : -1;
    if (step < 0)
        step = 0;
    if (step >= STEPS)
        step = STEPS - 1;
}

static void push(void)
{
    count = 0;
    kit_note("Reset");                  /* a note over the page, gone by itself */
}

static const struct kit_page page = {
    .build = build, .update = update, .main_dial = main_dial, .multi = multi, .push = push,
};

/* the word "counter" on the USB console */
static int cmd_counter(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    say("COUNTER: %d\n", count);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "counter", "", 0, "COUNTER: what it counted", cmd_counter },
};

const struct app_def app_def = {
    .name = "COUNTER",
    .commands = commands,
    .n_commands = 1,
    .shell = &kit_page_shell,           /* the kit's page: title, clock, battery, EXIT */
    .page = &page,
};

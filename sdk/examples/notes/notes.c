/* NOTES: a list of frequencies you marked, kept on the card. MARK adds the
 * frequency and mode the radio is on; UNDO takes the last one away. The
 * list is \SHACKBOX\APPDATA\NOTES\NOTES.TXT, plain text, one a line.
 *
 * What to learn here: a file is asked for, and is ready a little later.
 *   kit_file_read(), kit_file_write()   ask; they never wait
 *   kit_file_state()                    how it went: look in update()
 *   .card_poll, .card_busy in app_def   the kit does the work, and ShackBox
 *                                       waits for it when you leave */
#include "app_kit.h"
#include "kit_file.h"
#include "kit_page.h"
#include "kit_radio.h"
#include "lib.h"
#include "popup.h"
#include "remote.h"
#include "theme.h"

#define FILE_NAME "NOTES.TXT"
#define NOTES_MAX 7                     /* what the screen has room for */
#define NOTE_LEN  32

static char text[NOTES_MAX * NOTE_LEN + 1];     /* the file, as it is on the card */
static int text_n;
static enum { READING, READY, SAVING, BROKEN } state;
static int again;                       /* changed while it was being saved */

enum { MARK, UNDO, LEAVE };

static struct {
    lv_obj_t *list, *how;
    void (*exit)(void);
} ui;

static int lines(void)
{
    int n = 0;

    for (int i = 0; i < text_n; i++)
        n += text[i] == '\n';
    return n;
}

static void save(void)
{
    if (kit_file_write(FILE_NAME, text, (uint32_t)text_n))
        again = 1;                      /* the last one is still being saved: after it */
    else
        state = SAVING;
}

static void mark(void)
{
    struct kit_rx rx;

    if (lines() == NOTES_MAX) {
        kit_note("The list is full: UNDO first");
        return;
    }
    kit_rx_get(KIT_RX_MAIN, &rx);
    text_n += format(text + text_n, (int)sizeof text - text_n, "%u.%03u %s\n", (unsigned)(rx.hz / 1000),
                     (unsigned)(rx.hz % 1000), kit_mode_name(rx.mode));
}

static void undo(void)
{
    if (!text_n)
        return;
    text_n--;                           /* the last line's end, then the line */
    while (text_n && text[text_n - 1] != '\n')
        text_n--;
    text[text_n] = 0;
}

static void on_key(lv_event_t *e)
{
    int n = (int)(intptr_t)lv_event_get_user_data(e);

    if (n == LEAVE) {
        ui.exit();
        return;
    }
    if (state == READING || state == BROKEN)    /* never save over a list that was not read */
        return;
    if (n == MARK)
        mark();
    else
        undo();
    lv_label_set_text(ui.list, text);
    save();
}

static void key(lv_obj_t *root, int n, int x, int w, const char *t)
{
    lv_obj_t *k = ui_box(root, x, UI_PAGE_RETURN_Y, w, UI_POPUP_RETURN_H);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)n);
    if (t)
        lv_obj_center(ui_text(k, &ui_font_bold_16, UI_FG, t));
    else
        ui_return_icon(k);
}

static void build(lv_obj_t *root, int top, void (*exit)(void))
{
    ui.exit = exit;
    ui.list = ui_text(root, &ui_font_bold_16, UI_FG, "");
    lv_obj_set_pos(ui.list, 14, top + 8);
    ui.how = ui_text(root, &ui_font_semi_14, UI_FG, "Reading the card");
    lv_obj_align(ui.how, LV_ALIGN_TOP_RIGHT, -14, top + 8);
    key(root, MARK, 6, 100, "MARK");
    key(root, UNDO, 112, 100, "UNDO");
    key(root, LEAVE, LV_HOR_RES - 70, 64, 0);
    state = READING;
    if (kit_file_read(FILE_NAME, text, sizeof text - 1))
        state = BROKEN;
}

static void update(void)
{
    int s = kit_file_state();

    if (state != READING && state != SAVING)
        return;
    if (s == KIT_FILE_BUSY)
        return;
    if (state == READING && (s == KIT_FILE_DONE || s == KIT_FILE_NONE)) {   /* none yet: an empty list */
        text_n = s == KIT_FILE_DONE ? (int)kit_file_len() : 0;
        text[text_n] = 0;
        state = READY;
        lv_label_set_text(ui.list, text);
        lv_label_set_text(ui.how, s == KIT_FILE_DONE ? "Read from the card" : "No list yet");
    } else if (state == SAVING && s == KIT_FILE_DONE) {
        state = READY;
        lv_label_set_text(ui.how, "Saved");
        if (again) {
            again = 0;
            save();
        }
    } else {
        state = state == READING ? BROKEN : READY;
        lv_label_set_text(ui.how, s == KIT_FILE_NO_CARD ? "No card" : s == KIT_FILE_TOO_BIG ? "The file is too big" :
                          "The card gave an error");
    }
}

static const struct kit_page page = { .build = build, .update = update };

static int cmd_notes(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    say("NOTES: %d\n%s", lines(), text);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "notes", "", 0, "NOTES: the list", cmd_notes },
};

const struct app_def app_def = {
    .name = "NOTES",
    .commands = commands,
    .n_commands = 1,
    .card_poll = kit_file_poll,         /* kit_file.h needs these two */
    .card_busy = kit_file_busy,
    .shell = &kit_page_shell,
    .page = &page,
};

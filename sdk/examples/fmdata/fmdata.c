/* FMDATA: the raw FM discriminator on the screen, for a decoder of an FM
 * data signal (a pager, AIS, a telemetry burst). It has no de-emphasis, no
 * squelch and no audio filter: what the receiver heard, 24000 samples a
 * second. Tune with MAIN; 12.5 / 6.25 kHz chooses how wide it listens.
 *
 * What to learn here:
 *   KIT_LISTEN_DISC           the rate that asks for the raw signal
 *   KIT_DISC_12K5, _6K25      the two receive paths that give it: tuned to
 *                             after kit_listen(), and put back before
 *                             kit_listen_stop()
 *   push()                    beside the page: it only copies and measures
 * Receive only: while the listener is set the radio refuses to transmit. */
#include "app_kit.h"
#include "kit_listen.h"
#include "kit_page.h"
#include "kit_radio.h"
#include "lib.h"
#include "popup.h"
#include "remote.h"
#include "theme.h"

#define POINTS 456                      /* a sample a dot: 19 ms */
#define TALL   130

/* what the listener has ready; both sides use it, so only between kit_lock and kit_unlock */
static int16_t ready[POINTS];
static int low, high;
static unsigned ready_seq;

static volatile unsigned long total;

/* ------------------------------------------------ the listener's side */

static int16_t now[POINTS];
static int now_n;

static void push(const int16_t *x, int n)
{
    total += (unsigned long)n;
    for (int i = 0; i < n; i++) {
        int lo = 32767, hi = -32768;

        if (now_n < POINTS)
            now[now_n++] = x[i];
        if (now_n < POINTS || i < n - 1)
            continue;
        for (int k = 0; k < POINTS; k++) {
            lo = now[k] < lo ? now[k] : lo;
            hi = now[k] > hi ? now[k] : hi;
        }
        kit_lock();
        memcpy(ready, now, sizeof ready);
        low = lo, high = hi;
        ready_seq++;
        kit_unlock();
        now_n = 0;
    }
}

static const struct kit_listener listener = { .rate = KIT_LISTEN_DISC, .push = push };

/* --------------------------------------------------- the page's side */

enum { WIDTH, LEAVE };

static struct {
    lv_obj_t *top, *line, *width, *text;
    void (*exit)(void);
    unsigned seq;
} ui;
static lv_point_precise_t dots[POINTS];
static struct kit_rx was;               /* where the radio was, to put it back */
static int narrow;

static void on_key(lv_event_t *e)
{
    if ((int)(intptr_t)lv_event_get_user_data(e) == LEAVE) {
        ui.exit();
        return;
    }
    narrow = !narrow;
    kit_rx_tune(KIT_RX_MAIN, was.hz, narrow ? KIT_DISC_6K25 : KIT_DISC_12K5);
    lv_label_set_text(ui.width, narrow ? "6.25 kHz" : "12.5 kHz");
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
    ui.seq = ready_seq;
    ui.top = ui_text(root, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(ui.top, 10, top + 6);
    box = ui_box(root, 6, top + 28, LV_HOR_RES - 12, TALL + 12);
    ui_panel_style(box, 6, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    ui.line = lv_line_create(box);
    lv_obj_set_pos(ui.line, 6, 6);
    lv_obj_set_style_line_color(ui.line, ui_c(UI_GREEN), 0);
    ui.width = key(root, WIDTH, 6, 110, narrow ? "6.25 kHz" : "12.5 kHz");
    ui.text = ui_text(root, &ui_font_semi_14, UI_DIM, "");
    lv_obj_set_pos(ui.text, 128, UI_PAGE_RETURN_Y + 10);
    key(root, LEAVE, LV_HOR_RES - 70, 64, 0);
}

static void update(void)
{
    static const char *const how[] = { "OFF", "WAITING", "LISTENING", "NO SIGNAL PATH" };
    static int16_t x[POINTS];           /* static: the stack is small */
    struct kit_rx rx;
    char line[80];
    int lo, hi;

    kit_rx_get(KIT_RX_MAIN, &rx);
    if (kit_listen_state() == KIT_LISTEN_OFF && rx.up) {
        was = rx;                       /* once: where the radio was; then the listener, then the path that feeds it */
        kit_listen(&listener);
        kit_rx_tune(KIT_RX_MAIN, was.hz, narrow ? KIT_DISC_6K25 : KIT_DISC_12K5);
    }
    format(line, sizeof line, "%u.%02u kHz   %s", (unsigned)(rx.hz / 1000), (unsigned)(rx.hz % 1000 / 10),
           how[kit_listen_state()]);
    if (strcmp(line, lv_label_get_text(ui.top)))
        lv_label_set_text(ui.top, line);
    if (ui.seq == ready_seq)
        return;
    kit_lock();                         /* a copy, quickly; drawn after */
    memcpy(x, ready, sizeof x);
    lo = low, hi = high;
    ui.seq = ready_seq;
    kit_unlock();
    for (int i = 0; i < POINTS; i++) {
        dots[i].x = i;
        dots[i].y = TALL / 2 - x[i] * (TALL / 2) / 32768;
    }
    lv_line_set_points(ui.line, dots, POINTS);
    format(line, sizeof line, "centre %d   swing %d", (hi + lo) / 2, hi - lo);
    lv_label_set_text(ui.text, line);
}

static void closed(void)
{
    if (was.up)
        kit_rx_tune(KIT_RX_MAIN, was.hz, was.mode);     /* put back first, then no listener */
    kit_listen_stop();
}

/* MAIN tunes, 100 Hz a step */
static void main_dial(int steps)
{
    if (!was.up)
        return;
    if (!kit_rx_tune(KIT_RX_MAIN, was.hz + (uint32_t)(steps * 100), KIT_MODE_KEEP))
        was.hz += (uint32_t)(steps * 100);
}

static const struct kit_page page = {
    .build = build, .update = update, .closed = closed, .main_dial = main_dial,
};

static int cmd_fmdata(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    say("FMDATA: %lu samples, %lu lost, centre %d, swing %d\n", total, (unsigned long)kit_listen_lost(),
        (high + low) / 2, high - low);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "fmdata", "", 0, "FMDATA: what it measured", cmd_fmdata },
};

const struct app_def app_def = {
    .name = "FMDATA",
    .commands = commands,
    .n_commands = 1,
    .keep_tune = 1,                     /* ShackBox comes back on the frequency tuned here */
    .shell = &kit_page_shell,
    .page = &page,
};

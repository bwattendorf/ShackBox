/* The OLIVIA page: see olivia_ui.h */
#include <string.h>
#include "dig_cfg2.h"
#include "dig_ui.h"
#include "gen_tx_text.h"
#include "lang.h"
#include "kit_page.h"
#include "olivia_rx.h"
#include "olivia_tx.h"
#include "kit_radio.h"
#include "stn_touch.h"
#include "kit_qso.h"
#include "theme.h"
#include "tx_guard.h"

#define KEY_H     28                    /* five keys over the return key */
#define KEY_DY    31
#define STEP_HZ   10                    /* a MULTI step */
#define CENTRE_HZ 1500                  /* CENTRE's */
#define INFO_Y    4                     /* under @top: the info line, */
#define TEXT_Y    24                    /* the text, */
#define TEXT_H    184
#define STATUS_Y  211                   /* the status line */
#define TEXT_X    6
#define TEXT_W    (DIG_UI_KEYS_X - 2 * TEXT_X)

/* as last left: saved in the settings (dig_cfg2.h), read when the page
 * opens */
static int mode_i, centre = CENTRE_HZ;

_Static_assert(DIG_CFG2_OLV_MODES == OLIVIA_MODES, "dig_cfg2 keeps every Olivia mode");
_Static_assert(DIG_CFG2_OLV_CENTRE == CENTRE_HZ, "dig_cfg2's centre default is CENTRE's");
_Static_assert(DIG_CFG2_OLV_LO == OLIVIA_TX_LOW_HZ && DIG_CFG2_OLV_HI == OLIVIA_TX_HIGH_HZ,
               "dig_cfg2's centre range is the page's");

/* the main receiver as it is now */
static struct kit_rx rx_now(void)
{
    struct kit_rx r;

    kit_rx_get(KIT_RX_MAIN, &r);
    return r;
}

static void cfg_save(void)
{
    struct dig_cfg2 c;

    dig_cfg2_load(&c);
    c.olivia.mode = mode_i;
    c.olivia.centre = centre;
    dig_cfg2_store(&c);
}

static struct {
    struct dig_page p;                  /* its keys and return key only: no waterfall */
    lv_obj_t *mode_val, *centre_val, *kbd_panel, *kbd_ta;
    uint32_t seq;
    int keys_shown, stopped;
} o;

static char text[OLIVIA_TEXT_N + 1];

static void start(void)
{
    olivia_rx_on(1, mode_i, centre);
}

static void on_mode(lv_event_t *e)
{
    (void)e;
    mode_i = (mode_i + 1) % OLIVIA_MODES;
    cfg_save();
    start();
}

static void on_centre(lv_event_t *e)
{
    (void)e;
    centre = CENTRE_HZ;
    cfg_save();
    start();
}

static void on_clear(lv_event_t *e)
{
    (void)e;
    olivia_rx_clear();
}

static void on_stop(lv_event_t *e)
{
    (void)e;
    if (olivia_tx_on_air()) {
        olivia_tx_stop();
        o.stopped = 1;
    }
}

/* The TX line: printable ASCII, sent in the page's mode and band */
static void close_line(void)
{
    if (o.kbd_panel)
        lv_obj_delete_async(o.kbd_panel);
    o.kbd_panel = o.kbd_ta = 0;
}

static void on_line(lv_event_t *e)
{
    int why;

    if (lv_event_get_code(e) == LV_EVENT_READY && o.kbd_ta) {
        why = olivia_tx_send(lv_textarea_get_text(o.kbd_ta), mode_i, centre, rx_now().hz, rx_now().mode);
        if (why != TXG_OK) {
            kit_note(why == TXG_LOCKED && olivia_tx_locked() ? tr(STR_OLIVIA_TX_LOCKED)
                         : why == TXG_LOCKED && olivia_tx_fits(mode_i, centre) ? tr(STR_OLIVIA_TX_BAND)
                         : why == TXG_NO_MODE ? tr(STR_OLIVIA_TX_USB_ONLY) : gen_tx_why_tr(why));
            return;                     /* the line kept: try again */
        }
        o.stopped = 0;
    }
    close_line();
}

static void on_tx(lv_event_t *e)
{
    lv_obj_t *kb;
    int ph = lv_obj_get_height(o.p.root) - o.p.top - 4;

    (void)e;
    close_line();
    o.kbd_panel = ui_box(o.p.root, 0, o.p.top, LV_HOR_RES, ph);
    ui_panel_style(o.kbd_panel, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(o.kbd_panel, LV_OBJ_FLAG_CLICKABLE);    /* touches stop here */
    lv_obj_set_pos(ui_text(o.kbd_panel, &ui_font_semi_14, UI_DIM, tr(STR_OLIVIA_TX_LINE)), 10, 4);
    o.kbd_ta = lv_textarea_create(o.kbd_panel);
    lv_textarea_set_one_line(o.kbd_ta, true);
    lv_textarea_set_max_length(o.kbd_ta, OLIVIA_TX_TEXT - 1);
    lv_obj_set_size(o.kbd_ta, LV_HOR_RES - 20, 36);
    lv_obj_set_pos(o.kbd_ta, 10, 24);
    kb = lv_keyboard_create(o.kbd_panel);
    ui_keyboard_look(kb);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_UPPER);
    lv_obj_set_size(kb, LV_HOR_RES, ph - 66);
    lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_keyboard_set_textarea(kb, o.kbd_ta);
    lv_obj_add_event_cb(kb, on_line, LV_EVENT_READY, 0);
    lv_obj_add_event_cb(kb, on_line, LV_EVENT_CANCEL, 0);
}

/* LOG: the call tapped in the received text onto the confirm card (none
 * tapped: it opens the call entry). Keys nothing. */
static void on_log(lv_event_t *e)
{
    char call[16];

    (void)e;
    stn_last_text_call(call, sizeof call);
    kit_qso_log(call, "OLIVIA", "", "599", "599");
}

void olivia_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *box;

    memset(&o, 0, sizeof o);
    {
        struct dig_cfg2 c;

        dig_cfg2_load(&c);
        mode_i = c.olivia.mode;
        centre = c.olivia.centre;
    }
    o.p.root = root;
    o.p.exit = exit;
    o.p.top = top;
    /* the frequency on the title's line, as dig_ui.c's pages */
    o.p.freq = ui_text(root, &ui_font_bold_16, UI_FG, "");
    lv_obj_set_pos(o.p.freq, 8, 2);
    o.p.mode = ui_text(root, &ui_font_bold_16, UI_GREEN, "");
    lv_obj_set_pos(o.p.mode, 92, 2);
    o.p.mode_shown = -1;
    o.p.info = ui_text(root, &ui_font_semi_14, UI_FG, "");
    lv_obj_set_pos(o.p.info, 8, top + INFO_Y);
    box = ui_box(root, TEXT_X, top + TEXT_Y, TEXT_W, TEXT_H);   /* clips the oldest off its top */
    ui_panel_style(box, 4, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    o.p.text = ui_text(box, &ui_font_semi_14, UI_FG, "");
    lv_label_set_long_mode(o.p.text, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(o.p.text, TEXT_W - 12);
    lv_obj_align(o.p.text, LV_ALIGN_BOTTOM_LEFT, 6, -3);
    stn_touch_text(o.p.text);           /* a call in the text tapped: its station */
    dig_page_log_key(&o.p, on_log);
    kit_qso_set_busy(olivia_tx_on_air); /* never over the stop key, also before it is on the air */
    o.p.status = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(o.p.status, 8, top + STATUS_Y);
    dig_page_key(&o.p, top + 2, KEY_H, on_mode, tr(STR_OLIVIA_MODE), &o.mode_val);
    dig_page_key(&o.p, top + 2 + KEY_DY, KEY_H, on_centre, tr(STR_OLIVIA_CENTRE), &o.centre_val);
    dig_page_key(&o.p, top + 2 + 2 * KEY_DY, KEY_H, on_clear, tr(STR_OLIVIA_CLEAR), 0);
    dig_page_key(&o.p, top + 2 + 3 * KEY_DY, KEY_H, on_tx, tr(STR_OLIVIA_TX), 0);
    dig_page_key(&o.p, top + 2 + 4 * KEY_DY, KEY_H, on_stop, tr(STR_OLIVIA_STOP), 0);
    dig_page_return(&o.p, top + 190);
    o.keys_shown = -1;
    o.seq = 0xFFFFFFFFu;                /* drawn at once */
    start();
}

void olivia_ui_update(void)
{
    struct olivia_rx_status s;
    const struct olivia_mode *m = &olivia_modes[mode_i];
    struct kit_rx rx;
    uint32_t seq;
    char t[96];
    int keys = mode_i * 4096 + centre;

    olivia_tx_poll();                   /* the line's transmission ended when it is out */
    if (!o.p.root)
        return;
    rx = rx_now();
    if (rx.hz != o.p.hz_shown) {
        o.p.hz_shown = rx.hz;
        lv_label_set_text_fmt(o.p.freq, "%d.%03d.%02d", (int)(rx.hz / 1000000), (int)(rx.hz / 1000 % 1000), (int)(rx.hz % 1000 / 10));
    }
    if (rx.mode != o.p.mode_shown) {
        o.p.mode_shown = rx.mode;
        lv_label_set_text(o.p.mode, rx.mode <= KIT_WFM ? kit_mode_name(rx.mode) : "");
    }
    olivia_rx_status(&s);
    if (keys != o.keys_shown) {
        o.keys_shown = keys;
        lv_label_set_text_fmt(o.mode_val, "%d/%d", m->tones, m->bw_hz);
        lv_label_set_text_fmt(o.centre_val, "%d", centre);
    }
    seq = olivia_rx_text(text, sizeof text, o.seq);
    if (seq != o.seq) {
        o.seq = seq;
        lv_label_set_text(o.p.text, text);
    }
    lv_snprintf(t, sizeof t, tr(STR_OLIVIA_INFO), m->tones, m->bw_hz, centre - m->bw_hz / 2, centre + m->bw_hz / 2,
                s.locked ? tr(STR_OLIVIA_LOCKED) : tr(STR_OLIVIA_SEARCHING), s.quality);
    dig_page_set(o.p.info, o.p.info_shown, t);
    if (olivia_tx_on_air())
        lv_snprintf(t, sizeof t, "%s", tr(STR_OLIVIA_SENDING));
    else if (olivia_tx_refused())
        lv_snprintf(t, sizeof t, "%s", tr(STR_OLIVIA_TX_REFUSED));
    else if (o.stopped)
        lv_snprintf(t, sizeof t, "%s", tr(STR_OLIVIA_TX_STOPPED));
    else if (rx_now().mode != KIT_USB)
        lv_snprintf(t, sizeof t, "%s", tr(STR_OLIVIA_THE_RADIO_IN));
    else if (s.busy)
        lv_snprintf(t, sizeof t, "%s", tr(STR_OLIVIA_BUSY));
    else if (!s.on)
        lv_snprintf(t, sizeof t, "%s", tr(STR_OLIVIA_STARTING));
    else if (s.bad)
        lv_snprintf(t, sizeof t, "%s", tr(STR_OLIVIA_BAD));
    else
        lv_snprintf(t, sizeof t, "%s", tr(STR_OLIVIA_LISTENING));
    dig_page_set(o.p.status, o.p.status_shown, t);
}

void olivia_ui_dial(int steps)
{
    if (!o.p.root)
        return;
    centre += steps * STEP_HZ;
    centre = centre < OLIVIA_TX_LOW_HZ ? OLIVIA_TX_LOW_HZ : centre > OLIVIA_TX_HIGH_HZ ? OLIVIA_TX_HIGH_HZ : centre;
    cfg_save();                         /* settings.c writes the card 5 s after the last step */
    start();
}

void olivia_ui_closed(void)
{
    olivia_tx_stop();                   /* nobody left to end it: now */
    o.kbd_panel = o.kbd_ta = 0;         /* deleted with the page */
    o.p.root = 0;
    olivia_rx_on(0, mode_i, centre);
}

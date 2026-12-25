/* P25 TRUNK's screen: see p25t_ui.h. Receive only. */
#include <string.h>
#include "p25t_ui.h"
#include "p25t_run.h"
#include "dig_ui.h"
#include "kit_page.h"
#include "kit_radio.h"
#include "lang.h"
#include "popup.h"
#include "sd_paths.h"
#include "theme.h"

#define LIST_X   2
#define LIST_W   (DIG_UI_KEYS_X - 8)
#define INFO_Y   2
#define SITE_Y   22
#define CNT_Y    40
#define CALL_Y   60
#define LIST_Y   86
#define ROW_H    17
#define EV_ROWS  6
#define NOSIG_MS 4000                   /* no samples this long: "no signal" */

enum { K_HOLD, K_LOCK, K_CLEAR, K_RELOAD, K_N };

static struct {
    lv_obj_t *root, *info, *site, *counts, *call, *row[EV_ROWS], *note;
    lv_obj_t *hold_val;
    void (*exit)(void);
    int built;
    uint32_t seq_shown;
    uint32_t was_hz;
    int was_mode, tuned;
} u;

/* "460.5000" for @hz (100 Hz resolution), "-" for 0 */
static void freq_text(char *t, int size, uint32_t hz)
{
    if (!hz)
        lv_snprintf(t, size, "-");
    else
        lv_snprintf(t, size, "%lu.%04lu", (unsigned long)(hz / 1000000u), (unsigned long)(hz % 1000000u / 100u));
}

static lv_obj_t *clipped(int x, int y, int w, const lv_font_t *f, uint32_t colour)
{
    lv_obj_t *l = ui_text(u.root, f, colour, "");

    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_CLIP);
    return l;
}

static void on_key(lv_event_t *e)
{
    int k = (int)(intptr_t)lv_event_get_user_data(e);

    if (k < 0) {                        /* the return icon */
        if (u.exit)
            u.exit();
        return;
    }
    switch (k) {
    case K_HOLD:
        p25t_run_hold();
        break;
    case K_LOCK:
        p25t_run_lock();
        break;
    case K_CLEAR:
        p25t_run_clear();
        break;
    case K_RELOAD:
        p25t_run_reload();
        {
            char n[48];

            lv_snprintf(n, sizeof n, tr(STR_P25_RELOADING), TRUNK_FILE);
            kit_note(n);
        }
        break;
    default:
        break;
    }
    u.seq_shown = 0xFFFFFFFFu;           /* redraw next update */
}

static lv_obj_t *key(int y, int h, int idx, const char *name, lv_obj_t **val)
{
    lv_obj_t *k = ui_box(u.root, DIG_UI_KEYS_X, y, DIG_UI_KEY_W, h), *l;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(0x34445C), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)idx);
    l = ui_text(k, &ui_font_bold_16, UI_FG, name);
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, val ? 0 : 7);
    if (val) {
        *val = ui_text(k, &ui_font_semi_12, UI_CYAN, "");
        lv_obj_align(*val, LV_ALIGN_BOTTOM_MID, 0, -1);
    }
    return k;
}

void p25t_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    memset(&u, 0, sizeof u);
    u.root = root;
    u.exit = exit;
    u.info = clipped(LIST_X + 4, top + INFO_Y, LIST_W - 8, &ui_font_bold_16, UI_FG);
    u.site = clipped(LIST_X + 4, top + SITE_Y, LIST_W - 8, &ui_font_semi_12, UI_DIM);
    u.counts = clipped(LIST_X + 4, top + CNT_Y, LIST_W - 8, &ui_font_semi_12, UI_DIM);
    u.call = clipped(LIST_X + 4, top + CALL_Y, LIST_W - 8, &ui_font_bold_18, UI_CYAN);
    for (int i = 0; i < EV_ROWS; i++)
        u.row[i] = clipped(LIST_X + 4, top + LIST_Y + i * ROW_H, LIST_W - 8, &ui_font_semi_12, UI_FG);
    u.note = ui_text(root, &ui_font_semi_12, UI_AMBER, "");
    lv_label_set_long_mode(u.note, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(u.note, LIST_W - 8);
    lv_obj_set_pos(u.note, LIST_X + 4, top + LIST_Y + EV_ROWS * ROW_H + 2);
    key(top + 4, 34, K_HOLD, tr(STR_P25_HOLD), &u.hold_val);
    key(top + 40, 34, K_LOCK, tr(STR_P25_LOCK), 0);
    key(top + 76, 34, K_CLEAR, tr(STR_P25_CLEAR), 0);
    key(top + 112, 34, K_RELOAD, tr(STR_P25_RELOAD), 0);
    ui_return_icon(key(UI_PAGE_RETURN_Y, UI_POPUP_RETURN_H, -1, "", 0));
    u.seq_shown = 0xFFFFFFFFu;
    u.built = 1;
    /* the listener first: keying refused before the radio is tuned */
    if (!p25t_run_listen(1)) {
        struct kit_rx r;

        kit_rx_get(KIT_RX_MAIN, &r);
        u.was_hz = r.hz;
        u.was_mode = r.mode;
        u.tuned = 1;                     /* the follower retunes; put it back at EXIT */
    }
    p25t_ui_update();
}

static const char *state_name(int s)
{
    switch (s) {
    case 1:
        return tr(STR_P25_HUNTING);
    case 2:
        return tr(STR_P25_ON_CONTROL);
    case 3:
        return tr(STR_P25_ON_CALL);
    case 4:
        return tr(STR_P25_HANG);
    default:
        return tr(STR_P25_IDLE);
    }
}

/* one event into @t, its colour into *@col */
static void ev_text(char *t, int size, const struct sbx_p25t_event *e, uint32_t *col)
{
    char f[16];
    const char *nm;

    *col = UI_FG;
    freq_text(f, sizeof f, e->freq_hz);
    switch (e->kind) {
    case SBX_P25T_EV_GRANT:
        nm = p25t_run_name(e->tg);
        lv_snprintf(t, size, "%s %u %s%s%s", tr(STR_P25_EV_GRANT), e->tg, nm, nm[0] ? " " : "", f);
        break;
    case SBX_P25T_EV_CALL_START:
        nm = p25t_run_name(e->tg);
        lv_snprintf(t, size, "%s %u %s%s%s", tr(STR_P25_EV_CALL), e->tg, nm, nm[0] ? " " : "", f);
        *col = UI_CYAN;
        break;
    case SBX_P25T_EV_CALL_END:
        lv_snprintf(t, size, "%s %u", tr(STR_P25_EV_END), e->tg);
        break;
    case SBX_P25T_EV_ENCRYPTED:
        lv_snprintf(t, size, "%s %u (alg %u)", tr(STR_P25_EV_ENC), e->tg, e->flags);
        *col = UI_AMBER;
        break;
    case SBX_P25T_EV_PHASE2:
        lv_snprintf(t, size, "%s %u", tr(STR_P25_EV_TDMA), e->tg);
        *col = UI_AMBER;
        break;
    case SBX_P25T_EV_BLOCKED:
        lv_snprintf(t, size, "%s %u %s", tr(STR_P25_EV_BLOCKED), e->tg, f);
        *col = UI_AMBER;
        break;
    case SBX_P25T_EV_OUT_OF_RANGE:
        lv_snprintf(t, size, "%s %u %s", tr(STR_P25_EV_OOR), e->tg, f);
        *col = UI_AMBER;
        break;
    case SBX_P25T_EV_NO_FREQ:
        lv_snprintf(t, size, "%s %u", tr(STR_P25_EV_NOFREQ), e->tg);
        break;
    case SBX_P25T_EV_CC_FOUND:
        lv_snprintf(t, size, "%s %s NAC %03X", tr(STR_P25_EV_CONTROL), f, e->nac);
        *col = UI_GREEN;
        break;
    case SBX_P25T_EV_CC_LOST:
        lv_snprintf(t, size, "%s", tr(STR_P25_EV_CTRL_LOST));
        *col = UI_AMBER;
        break;
    case SBX_P25T_EV_SITE:
        lv_snprintf(t, size, "%s %03X-%u %u-%u", tr(STR_P25_EV_SITE), e->sysid, e->rfss, e->rfss, e->site);
        *col = UI_DIM;
        break;
    case SBX_P25T_EV_UNKNOWN:
        lv_snprintf(t, size, "%s", tr(STR_P25_EV_UNKNOWN));
        *col = UI_DIM;
        break;
    default:
        t[0] = 0;
        break;
    }
}

void p25t_ui_update(void)
{
    struct p25t_view v;
    struct p25t_summary s;
    struct kit_rx rx;
    char t[120], f[16];
    uint32_t now;

    if (!u.built)
        return;
    p25t_run_view(&v);
    if (v.seq == u.seq_shown)
        return;
    u.seq_shown = v.seq;
    p25t_run_summary(&s);
    kit_rx_get(KIT_RX_MAIN, &rx);
    now = lv_tick_get();

    /* info: state + control channel + NAC */
    freq_text(f, sizeof f, v.st.cc_hz);
    lv_snprintf(t, sizeof t, "%s  CC %s  NAC %03X", state_name(v.st.state), f, v.st.nac);
    lv_label_set_text(u.info, t);

    /* site identity */
    if (v.st.wacn || v.st.sysid)
        lv_snprintf(t, sizeof t, "WACN %05lX  SYS %03X  RFSS %u  SITE %u", (unsigned long)v.st.wacn, v.st.sysid,
                    v.st.rfss, v.st.site);
    else
        lv_snprintf(t, sizeof t, "%s", tr(STR_P25_NO_SITE));
    lv_label_set_text(u.site, t);

    /* counts */
    lv_snprintf(t, sizeof t, tr(STR_P25_COUNTS), (unsigned long)v.st.tsbk_ok, (unsigned long)v.st.tsbk_bad,
                (unsigned long)v.st.calls, (unsigned long)v.st.encrypted, (unsigned long)v.refused);
    lv_label_set_text(u.counts, t);

    /* the active call */
    if (v.st.state == 3 || v.st.state == 4) {
        const char *nm = p25t_run_name(v.st.tg);
        int at;

        freq_text(f, sizeof f, v.st.voice_hz);
        at = lv_snprintf(t, sizeof t, "%u %s%s%s", v.st.tg, nm, nm[0] ? "  " : "", f);
        if (v.st.src && at > 0 && at < (int)sizeof t)
            lv_snprintf(t + at, (int)sizeof t - at, "  src %lu", (unsigned long)v.st.src);
        lv_label_set_text(u.call, t);
        lv_obj_set_style_text_color(u.call, ui_c(UI_CYAN), 0);
    } else {
        lv_label_set_text(u.call, tr(STR_P25_NO_CALL));
        lv_obj_set_style_text_color(u.call, ui_c(UI_DIM), 0);
    }

    /* the recent events, newest first */
    for (int i = 0; i < EV_ROWS; i++) {
        uint32_t col;

        if ((uint32_t)i < v.ev_head) {
            const struct sbx_p25t_event *e = &v.ev[(v.ev_head - 1 - (uint32_t)i) % P25T_EV_N];

            ev_text(t, sizeof t, e, &col);
            lv_label_set_text(u.row[i], t);
            lv_obj_set_style_text_color(u.row[i], ui_c(col), 0);
        } else {
            lv_label_set_text(u.row[i], "");
        }
    }

    /* HOLD key shows the held talk group */
    if (v.hold_tg)
        lv_label_set_text_fmt(u.hold_val, "%u", v.hold_tg);
    else
        lv_label_set_text(u.hold_val, "");

    /* the note at the bottom: why nothing, or receive-only */
    if (!s.found)
        lv_snprintf(t, sizeof t, tr(STR_P25_NO_FILE), TRUNK_FILE);
    else if (s.n_cc == 0)
        lv_snprintf(t, sizeof t, tr(STR_P25_NO_CC), TRUNK_FILE);
    else if (!v.listening)
        lv_snprintf(t, sizeof t, "%s", tr(STR_P25_OFF));
    else if (rx.mode != KIT_DISC_12K5)
        lv_snprintf(t, sizeof t, "%s", tr(STR_P25_TUNING));
    else if (now - v.last_sample_ms > NOSIG_MS)
        lv_snprintf(t, sizeof t, "%s", tr(STR_P25_NO_SIGNAL));
    else
        lv_snprintf(t, sizeof t, tr(STR_P25_NOTE), s.n_cc, s.n_tg, v.n_lock);
    lv_label_set_text(u.note, t);
}

void p25t_ui_closed(void)
{
    if (!u.built)
        return;
    u.built = 0;
    u.root = 0;
    if (u.tuned)
        kit_rx_tune(KIT_RX_MAIN, u.was_hz, u.was_mode);     /* the radio as the page found it */
    p25t_run_listen(0);                 /* the listener let go: keying allowed again */
}

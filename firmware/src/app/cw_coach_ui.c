/* The CW page's coach: see cw_coach_ui.h */
#include <string.h>
#include "FreeRTOS.h"
#include "cw_coach.h"
#include "cw_coach_ui.h"
#include "dig_rx.h"
#include "entry.h"
#include "kmem.h"
#include "lang.h"
#include "lib.h"
#include "menu_ui.h"
#include "qso_entry.h"
#include "radio.h"
#include "settings.h"
#include "shackbox_cwassist.h"
#include "theme.h"
#include "tx_guard.h"

#define KEYS   8
#define KIND_MORE 10                    /* ANSWER wider than the others */
#define KEY_H  27
#define KEY_Y  (CW_COACH_UI_TALL - KEY_H - 3)

static const char *const rsts[] = { "599", "579", "559", "339" };
#define RST_N (int)(sizeof rsts / sizeof rsts[0])

static struct {
    lv_obj_t *box, *heard, *speed, *advice, *next, *key[KEYS], *kind_t, *rst_t, *next_t;
    struct cw_coach_heard h;
    char call[CWC_CALL];                /* the station we work, once CALL is touched */
    char mycall[CWC_TEXT];
    char text[KMEM_SEND_MAX + 1];       /* the message on the panel, */
    uint32_t ticket;                    /* .. the helper's for it */
    char word[80];                      /* the newest word's meaning */
    int answer, rst, rst_set, waiting;
    uint32_t seq, seq_at;               /* the text's; when it last changed (lv_tick_get) */
    int advice_now;
    struct cw_coach_mark mark;          /* waiting: what was heard before our message */
    char snr_call[CWC_CALL];
    int dirty, snr, wpm_shown, key_wpm_shown;
} c = { .answer = 1 };

static int step(void)
{
    return sbx_cwa_qso_step();
}

/* the station's fields given to the helper; the text on the panel follows */
static void station(void)
{
    struct settings s;

    settings_get(&s);
    format(c.mycall, sizeof c.mycall, "%s", s.ft8_call[0] ? s.ft8_call : s.my_call);
    sbx_cwa_qso_station(c.mycall, rsts[c.rst], "", 0, 0);
}

void cw_coach_ui_new(void)
{
    cw_coach_clear(&c.h);
    c.call[0] = c.word[0] = c.snr_call[0] = 0;
    c.rst_set = c.waiting = c.snr = 0;
    c.dirty = 1;
    if (!c.box)
        return;
    station();
    sbx_cwa_qso_start(c.answer ? SBX_CWA_QSO_ANSWER : SBX_CWA_QSO_RUN);
    sbx_cwa_qso_again();                /* no call yet */
}

static void take(const char *call)
{
    if (sbx_cwa_qso_call(call))
        return;                         /* not a call */
    format(c.call, sizeof c.call, "%s", call);
    if (!c.rst_set)                     /* the honest report, as the page hears them */
        for (int i = 0; i < RST_N; i++)
            if (!strcmp(rsts[i], cw_coach_rst(c.snr)))
                c.rst = i;
    station();
    c.dirty = 1;
}

/* the one way out: @text once, at the keyer's speed (kmem.h). 1 if it was
 * asked for; the note says what came of it */
static int send_text(const char *text)
{
    struct sbx_kmem_ctx k;
    char t[KMEM_SEND_MAX + 1], line[96];
    int r, wpm = kmem_wpm();

    memset(&k, 0, sizeof k);
    format(t, sizeof t, "%s", text);
    r = kmem_send(KMEM_SEND_TEXT, &k, 0, wpm, radio.mode, t, sizeof t);
    if (r == TXG_OK)
        return 1;
    if (r == TXG_TX_OFF)
        format(line, sizeof line, "%s", tr(STR_CCH_TX_OFF));
    else if (r == TXG_LOCKED)
        format(line, sizeof line, "%s",
               tr_id(kmem_locked_why(wpm) == KMEM_LOCKED_SPEED ? STR_KMEM_LOCKED_SPEED : STR_KMEM_LOCKED));
    else
        format(line, sizeof line, "%s", r < 0 ? tr(STR_KMEM_NOT_SENDABLE) : tx_guard_why_text(r));
    menu_ui_note(line);
    return 0;
}

/* our message is out: now listen */
static void sent(void)
{
    c.waiting = 1;
    cw_coach_mark(&c.mark, &c.h);
    c.dirty = 1;
}

static void on_send(lv_event_t *e)
{
    char t[sizeof c.text];

    (void)e;
    if (!c.text[0]) {
        menu_ui_note(tr_id(step() >= 3 ? STR_CCH_DONE : !c.mycall[0] ? STR_CCH_NO_CALL_OF_MINE : STR_CCH_TAKE_FIRST));
        return;
    }
    if (!send_text(c.text))
        return;                         /* refused: the same message still next */
    sbx_cwa_qso_confirm(c.ticket, t, sizeof t);         /* the step after it */
    sent();
}

static void on_agn(lv_event_t *e)
{
    (void)e;
    if (send_text("AGN AGN PSE K"))
        sent();
}

static void on_qrs(lv_event_t *e)
{
    (void)e;
    if (send_text("PSE QRS QRS K"))
        sent();
}

static void on_kind(lv_event_t *e)
{
    (void)e;
    c.answer = !c.answer;
    cw_coach_ui_new();
    dig_rx_clear();
}

static void typed(const char *text)
{
    if (c.box && text && text[0])
        take(text);
}

static void on_call(lv_event_t *e)
{
    (void)e;
    if (c.h.call[0] && strcmp(c.h.call, c.call)) {
        take(c.h.call);
        return;
    }
    ui_entry_open(tr(STR_KMEM_TYPE_CALL), UI_ENTRY_CALL, c.call, 10, typed);
    ui_entry_web_enter_ok();            /* its ENT sends nothing (entry.h) */
}

static void on_rst(lv_event_t *e)
{
    (void)e;
    c.rst = (c.rst + 1) % RST_N;
    c.rst_set = 1;
    station();
    c.dirty = 1;
}

static void on_back(lv_event_t *e)
{
    (void)e;
    sbx_cwa_qso_back();
    c.waiting = 0;
    c.dirty = 1;
}

/* sent by hand, or not wanted: the next message. After the last: LOG's card
 * with the contact, and a new one begins */
static void on_next(lv_event_t *e)
{
    (void)e;
    if (step() < 3) {
        int behind = c.advice_now == CWA_GO_NEXT;

        sbx_cwa_qso_skip();
        if (behind)
            c.dirty = 1;                /* their answer is here already: nothing to wait for */
        else
            sent();
        return;
    }
    {
        struct qso_draft d;

        qso_draft_init(&d);
        format(d.call, sizeof d.call, "%s", c.call);
        format(d.rst_sent, sizeof d.rst_sent, "%s", rsts[c.rst]);
        if (c.h.rst[0])
            format(d.rst_rcvd, sizeof d.rst_rcvd, "%s", c.h.rst);
        cw_coach_ui_new();
        dig_rx_clear();
        qso_offer(&d);
    }
}

static lv_obj_t *key(int k, int w, lv_event_cb_t cb, const char *name)
{
    int dx = (w - 4 - KIND_MORE) / KEYS;
    lv_obj_t *o = ui_box(c.box, 3 + k * dx + (k ? KIND_MORE : 0), KEY_Y, dx - 3 + (k ? 0 : KIND_MORE), KEY_H), *l;

    ui_tile_style(o, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(o, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(o, cb, LV_EVENT_CLICKED, 0);
    l = ui_text(o, &ui_font_semi_12, UI_FG, name);
    lv_obj_center(l);
    c.key[k] = o;
    return l;
}

static lv_obj_t *line(int y, const lv_font_t *font, uint32_t colour, int w)
{
    lv_obj_t *l = ui_text(c.box, font, colour, "");

    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_size(l, w, lv_font_get_line_height(font));
    lv_obj_set_pos(l, 6, y);
    return l;
}

void cw_coach_ui_open(lv_obj_t *root, int x, int y, int w)
{
    if (c.box)
        return;
    c.box = ui_box(root, x, y, w, CW_COACH_UI_TALL);
    ui_panel_style(c.box, 4, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    c.heard = line(2, &ui_font_semi_14, UI_FG, w - 130);
    c.speed = line(3, &ui_font_semi_12, UI_DIM, 116);
    lv_obj_set_x(c.speed, w - 122);
    lv_obj_set_style_text_align(c.speed, LV_TEXT_ALIGN_RIGHT, 0);
    c.advice = line(22, &ui_font_semi_14, UI_CYAN, w - 12);
    c.next = line(43, &ui_font_semi_14, UI_AMBER, w - 12);
    c.kind_t = key(0, w, on_kind, "");
    key(1, w, on_call, tr(STR_CCH_CALL));
    c.rst_t = key(2, w, on_rst, "");
    key(3, w, on_agn, "AGN?");
    key(4, w, on_qrs, "QRS");
    key(5, w, on_back, tr(STR_CCH_BACK));
    c.next_t = key(6, w, on_next, "");
    key(7, w, on_send, tr(STR_KMEM_SEND));
    c.seq = 0xFFFFFFFFu;
    c.wpm_shown = c.key_wpm_shown = -1;
    cw_coach_ui_new();
}

void cw_coach_ui_gone(void)
{
    c.box = 0;
}

void cw_coach_ui_close(void)
{
    if (c.box)
        lv_obj_delete(c.box);
    c.box = 0;
}

int cw_coach_ui_is_open(void)
{
    return c.box != 0;
}

const char *cw_coach_ui_word(void)
{
    return c.box ? c.word : "";
}

static void meaning(void)
{
    const char *const t[] = { tr(STR_CCH_WORDS_1), tr(STR_CCH_WORDS_2), tr(STR_CCH_WORDS_3) };
    char m[56];

    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++)
        if (cw_coach_meaning(t[i], c.h.last, m, sizeof m)) {
            format(c.word, sizeof c.word, "%s: %s", c.h.last, m);
            return;
        }
}

static void show(void)
{
    static const uint16_t say[CWA_N] = {
        [CWA_NO_CALL_OF_MINE] = STR_CCH_NO_CALL_OF_MINE, [CWA_LISTEN] = STR_CCH_LISTEN, [CWA_TAKE] = STR_CCH_TAKE,
        [CWA_HOLD] = STR_CCH_HOLD, [CWA_SEND_CALL] = STR_CCH_SEND_CALL, [CWA_BUSY] = STR_CCH_BUSY,
        [CWA_SEND_REPORT] = STR_CCH_SEND_REPORT, [CWA_SEND_73] = STR_CCH_SEND_73, [CWA_BYE] = STR_CCH_BYE,
        [CWA_WAIT] = STR_CCH_WAIT, [CWA_WAIT_REPORT] = STR_CCH_WAIT_REPORT,
        [CWA_WAIT_73] = STR_CCH_WAIT_73, [CWA_QUIET] = STR_CCH_QUIET, [CWA_GO_NEXT] = STR_CCH_GO_NEXT, [CWA_NO_ANSWER] = STR_CCH_NO_ANSWER, [CWA_RUN_CQ] = STR_CCH_RUN_CQ,
        [CWA_AGAIN] = STR_CCH_AGAIN, [CWA_SLOWER] = STR_CCH_SLOWER, [CWA_DONE] = STR_CCH_DONE,
    };
    struct cw_coach_qso q = { c.answer, step(), c.call, c.waiting };
    int a = cw_coach_advice(&c.h, &q, c.mycall), go;
    char t[KMEM_SEND_MAX + 24];

    if (sbx_cwa_qso_prepare(c.text, sizeof c.text, &c.ticket) < 0)
        c.text[0] = 0;
    c.advice_now = a;
    format(t, sizeof t, "%s%s  %s  %s  %s", c.h.call[0] ? c.h.call : c.call[0] ? c.call : "-",
           c.h.call[0] && c.h.guess ? "?" : "", c.h.rst, c.h.name, c.h.qth);
    lv_label_set_text(c.heard, t);
    lv_label_set_text(c.advice, tr_id(say[a]));
    if (q.step >= 3)
        t[0] = 0;
    else
        format(t, sizeof t, "%d/3  %s", q.step + 1, c.text[0] ? c.text : "-");
    lv_label_set_text(c.next, t);
    lv_label_set_text(c.kind_t, c.answer ? tr(STR_CCH_ANSWER) : "CQ");
    lv_label_set_text(c.rst_t, rsts[c.rst]);
    lv_label_set_text(c.next_t, tr_id(q.step >= 3 ? STR_QSO_LOG : STR_CCH_NEXT));
    /* the key to touch now, lit */
    go = a == CWA_TAKE ? 1 : a == CWA_AGAIN ? 5 : a == CWA_DONE || a == CWA_GO_NEXT ? 6
         : a == CWA_SEND_CALL || a == CWA_SEND_REPORT || a == CWA_SEND_73 || a == CWA_BYE || a == CWA_RUN_CQ || (a == CWA_QUIET && c.text[0]) ? 7 : -1;
    for (int i = 0; i < KEYS; i++)
        ui_tile_style(c.key[i], i == go ? UI_TILE_CYAN : UI_TILE_NORMAL);
}

void cw_coach_ui_update(const char *text, uint32_t seq, int wpm, int snr_db)
{
    int mine = kmem_wpm();
    char t[48];

    if (!c.box)
        return;
    if (seq != c.seq) {
        c.seq = seq;
        c.seq_at = lv_tick_get();
        c.h.quiet = 0;
        cw_coach_read(&c.h, c.mycall, text);
        cw_coach_level(&c.snr, c.snr_call, &c.h, snr_db);
        meaning();
        if (c.waiting && !radio_tx.on && cw_coach_answered(&c.mark, &c.h))
            c.waiting = 0;              /* somebody sends */
        c.dirty = 1;
    } else if (!c.h.quiet && c.h.words && lv_tick_elaps(c.seq_at) > (uint32_t)cw_coach_quiet_ms(wpm)) {
        c.h.quiet = 1;                  /* they stopped, K or not */
        c.dirty = 1;
    }
    if (wpm != c.wpm_shown || mine != c.key_wpm_shown) {
        int far = wpm > 0 && (wpm - mine > 4 || mine - wpm > 4);

        c.wpm_shown = wpm;
        c.key_wpm_shown = mine;
        if (wpm > 0)
            format(t, sizeof t, tr(STR_CCH_SPEED), wpm, mine);
        else
            format(t, sizeof t, tr(STR_CCH_MY_SPEED), mine);
        lv_label_set_text(c.speed, t);
        lv_obj_set_style_text_color(c.speed, ui_c(far ? UI_AMBER : UI_DIM), 0);
    }
    if (c.dirty) {
        c.dirty = 0;
        show();
    }
}

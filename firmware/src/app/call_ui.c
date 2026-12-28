/* Who is calling, and the RX HISTORY pages (call_ui.h). The GUI task's.
 *
 * What a call shows is worked out once (describe()), from the call as an
 * RX HISTORY entry, for the line, the card and both pages alike:
 *
 *   DMR, P25   the IDs; the caller's callsign, name and place from the ID
 *              database when it has them, else the number
 *   NXDN       the IDs (no database: NXDN IDs are the network's own)
 *   YSF, M17   the callsigns sent
 *   D-STAR     MY / its suffix, UR, the repeaters, the slow-data message
 *
 * and what is still open then (a callsign mode's name and place, an ID that
 * is not in the database) from the one station look-up (stn_card.h).
 */
#include "FreeRTOS.h"
#include "task.h"
#include "call_alert_ui.h"
#include "call_log.h"
#include "call_path.h"
#include "duplex.h"
#include "hotspot.h"
#include "nt.h"
#include "call_rx.h"
#include "call_ui.h"
#include "beep.h"
#include "dials.h"
#include "flags.h"
#include "ids.h"
#include "cp_call.h"
#include "keys.h"
#include "layout.h"
#include "popup.h"
#include "scope.h"
#include "settings.h"
#include "softkeys.h"
#include "stn_guard.h"
#include "stn_touch.h"
#include "stn_card.h"
#include "stn_heard.h"
#include "theme.h"
#include "lang.h"
#include "needed.h"
#include "needed_who.h"
#include "radio.h"
#include "qso_entry.h"
#include "qso_needed.h"
#ifdef SBX_FREEDV
#include "../modes/fdv.h"
#endif

#define HOLD_MS 5000                    /* a call stays on show this long after it ends */
#define ROWS    7                       /* the history list's rows on a page */
#define DASH_ROWS 4                     /* the dashboard's last heard */
#define CLEAR_MS 3000                   /* CLEAR: a second touch within this clears */

#define ARROW "\xE2\x86\x92"            /* -> */
#define DOT   "\xC2\xB7"                /* the middle dot */

/* ------------------------------------------------------------ what to show */

struct desc {
    char caller[24];                    /* the callsign, or the ID */
    char sub[64];                       /* under it: "ID 3027527"; D-STAR: UR and the repeaters */
    char name[48];                      /* the database's name; D-STAR: "/ 705" */
    char place[112];                    /* city, state, country; D-STAR: the message */
    int place_msg;                      /* place is a message: amber */
    char dst[32];                       /* "TG 46001", "ALL", "-> 1234", "CQCQCQ" */
    char extra[32];                     /* "TS1 . CC1", "NAC 293", "RAN 1", "ENC" */
};

static const char *mode_name(int mode)
{
    switch (mode) {
    case CALL_DSTAR:  return "DV";
    case CALL_DMR:    return "DMR";
    case CALL_YSF:    return "YSF";
    case CALL_P25:    return "P25";
    case CALL_M17:    return "M17";
    case CALL_NXDN48: return "NXDN-N";
    case CALL_NXDN96: return "NXDN";
    case CALL_FDV:    return "FreeDV";
    default:          return "?";
    }
}

/* a call's ADIF mode for the NEEDED flags (needed.h): the mode the awards
 * rules read, not the short on-screen name */
static const char *needed_dv_mode(int mode)
{
    switch (mode) {
    case CALL_DSTAR:  return "DSTAR";
    case CALL_DMR:    return "DMR";
    case CALL_YSF:    return "C4FM";
    case CALL_P25:    return "P25";
    case CALL_M17:    return "M17";
    case CALL_NXDN48:
    case CALL_NXDN96: return "NXDN";
    case CALL_FDV:    return "FREEDV";
    default:          return "FM";
    }
}

/* the database's entry for @id: 1 and *in once looked up (asked for, the
 * first time: it comes a little later) */
static int lookup(uint32_t id, struct ids_info *in)
{
    int r = ids_get(id, in);

    if (r < 0)
        ids_want(id);
    return r > 0;
}

/* ", " and @b after what @out holds (either may be empty) */
static void join(char *out, int size, const char *b)
{
    int n = lv_strlen(out);

    if (b[0])
        lv_snprintf(out + n, size - n, "%s%s", n ? ", " : "", b);
}

/* @e's caller as a question for the station look-up */
static void caller_of(const struct call_entry *e, struct stn_q *q)
{
    lv_memzero(q, sizeof *q);
    if (e->have_ids) {
        q->id = e->src;
        q->id_kind = e->mode == CALL_P25 ? STN_ID_P25 : e->mode == CALL_DMR ? STN_ID_DMR : STN_ID_NXDN;
    } else {
        lv_snprintf(q->call, sizeof q->call, "%s", e->text[CALL_T_SRC]);
    }
}

/* what the call and the ID database leave open in @d, from the station
 * look-up; a D-STAR message stays where it is */
static void from_lookup(const struct call_entry *e, struct desc *d)
{
    struct stn_q q;
    struct stn_info i;

    if (e->mode == CALL_FDV || (d->place[0] && !d->place_msg && d->name[0]))
        return;
    caller_of(e, &q);
    if (!q.id && !q.call[0])
        return;
    (void)stn_ask(&q, 0, &i);
    if (e->have_ids && i.call[0] && !d->sub[0]) {
        lv_snprintf(d->caller, sizeof d->caller, "%s", i.call);
        lv_snprintf(d->sub, sizeof d->sub, tr(STR_CALL_ID), (unsigned long)e->src);
    }
    if (i.name[0] && (!d->name[0] || d->name[0] == '/')) {      /* D-STAR: "/ 705", the suffix, after it */
        char sfx[8];

        lv_snprintf(sfx, sizeof sfx, "%s", d->name);
        lv_snprintf(d->name, sizeof d->name, "%s%s%s", i.name, sfx[0] ? " " : "", sfx);
    }
    if (!d->place[0]) {
        join(d->place, sizeof d->place, i.city);
        join(d->place, sizeof d->place, i.state);
        join(d->place, sizeof d->place, i.country);
    }
}

/* a call's RADIO_* mode (CALL_* is the DSP's) */
static int radio_of(int mode)
{
    switch (mode) {
    case CALL_DSTAR:  return RADIO_DV;
    case CALL_DMR:    return RADIO_DMR;
    case CALL_YSF:    return RADIO_YSF;
    case CALL_P25:    return RADIO_P25;
    case CALL_M17:    return RADIO_M17;
    case CALL_NXDN48: return RADIO_NXDN48;
    default:          return RADIO_NXDN96;
    }
}

/* the repeater shift on @e's frequency in its mode, as the radio is set now */
static int shift_on(const struct call_entry *e)
{
    return duplex_dir_at(radio_of(e->mode), e->hz, 0) != DUP_SIMPLEX;
}

/* the code plug's word on the caller (cp_call.h: its own contact, then
 * its people): CPW_*; CPW_YES with the callsign, name and place in @d (a
 * name or place @d has already, the D-STAR suffix or message, kept) */
static int from_codeplug(const struct call_entry *e, struct desc *d)
{
    struct cp_who w;
    int id = e->mode == CALL_DMR || e->mode == CALL_P25 || e->mode == CALL_NXDN48 || e->mode == CALL_NXDN96;
    int r = cp_call_get(radio_of(e->mode), id ? e->src : 0, id ? "" : e->text[CALL_T_SRC], &w);

    if (r == CPW_YES) {
        char sfx[sizeof d->name];

        lv_snprintf(sfx, sizeof sfx, "%s", d->name);
        lv_snprintf(d->caller, sizeof d->caller, "%s", w.call);
        lv_snprintf(d->name, sizeof d->name, "%s%s%s", w.name, w.name[0] && sfx[0] ? "  " : "", sfx);
        if (!d->place[0])
            lv_snprintf(d->place, sizeof d->place, "%s", w.place);
    }
    return r;
}

static void describe(const struct call_entry *e, struct desc *d)
{
    const char (*t)[CALL_TEXT_MAX + 1] = e->text;

    lv_memzero(d, sizeof *d);
    switch (e->mode) {
    case CALL_DMR:
    case CALL_P25:
    case CALL_NXDN48:
    case CALL_NXDN96: {
        struct ids_info in;

        if (!e->have_ids)
            break;
        int cp = e->src ? from_codeplug(e, d) : CPW_NO;

        if (cp == CPW_YES) {
            lv_snprintf(d->sub, sizeof d->sub, tr(STR_CALL_ID), (unsigned long)e->src);
        } else if (cp != CPW_IDS && e->src) {
            /* not in the code plug (or not yet): what the call sends, its
             * talker alias, else the ID; IDS.BIN is not asked */
            if (t[CALL_T_ALIAS][0]) {
                lv_snprintf(d->caller, sizeof d->caller, "%s", t[CALL_T_ALIAS]);
                lv_snprintf(d->sub, sizeof d->sub, tr(STR_CALL_ID), (unsigned long)e->src);
            } else {
                lv_snprintf(d->caller, sizeof d->caller, "%lu", (unsigned long)e->src);
            }
        } else if (e->src && e->mode != CALL_NXDN48 && e->mode != CALL_NXDN96 && lookup(e->src, &in)) {
            lv_snprintf(d->caller, sizeof d->caller, "%s", in.callsign);
            lv_snprintf(d->sub, sizeof d->sub, tr(STR_CALL_ID), (unsigned long)e->src);
            lv_snprintf(d->name, sizeof d->name, "%s", in.name);
            join(d->place, sizeof d->place, in.city);
            join(d->place, sizeof d->place, in.state);
            join(d->place, sizeof d->place, in.country);
        } else if (e->src) {
            lv_snprintf(d->caller, sizeof d->caller, "%lu", (unsigned long)e->src);
        }
        if (e->flags & CALL_ALL)
            lv_snprintf(d->dst, sizeof d->dst, tr(STR_CALL_ALL));
        else
            lv_snprintf(d->dst, sizeof d->dst, e->flags & CALL_GROUP ? tr(STR_CALL_TG) : ARROW " %lu",
                        (unsigned long)e->dst);
        {
            char tg[17];                /* the talk group's name, from the code plug's destinations */

            if ((e->flags & (CALL_GROUP | CALL_ALL)) == CALL_GROUP && cp_call_tg(radio_of(e->mode), e->dst, tg)) {
                int n = lv_strlen(d->dst);

                lv_snprintf(d->dst + n, sizeof d->dst - n, " %s", tg);
            }
        }
        if (e->mode == CALL_DMR)
            lv_snprintf(d->extra, sizeof d->extra, "TS%d " DOT " CC%d", e->x1, e->x2);
        else if (e->mode == CALL_P25)
            lv_snprintf(d->extra, sizeof d->extra, tr(STR_CALL_NAC), (e->x1 & 0xFF) << 8 | (e->x2 & 0xFF));
        else
            lv_snprintf(d->extra, sizeof d->extra, tr(STR_CALL_RAN), e->x1);
        break;
    }
    case CALL_DSTAR:
        lv_snprintf(d->caller, sizeof d->caller, "%s", t[CALL_T_SRC]);
        if (t[CALL_T_SFX][0])
            lv_snprintf(d->name, sizeof d->name, "/ %s", t[CALL_T_SFX]);
        lv_snprintf(d->dst, sizeof d->dst, "%s", t[CALL_T_DST]);
        if (t[CALL_T_DST][0])
            lv_snprintf(d->sub, sizeof d->sub, tr(STR_CALL_UR), t[CALL_T_DST]);
        if (t[CALL_T_RPT1][0] && t[CALL_T_RPT1][0] != '*' && t[CALL_T_RPT1][0] != ' ') {
            int n = lv_strlen(d->sub);

            lv_snprintf(d->sub + n, sizeof d->sub - n, tr(STR_CALL_RPT1_RPT2), n ? "   " : "",
                        t[CALL_T_RPT1], t[CALL_T_RPT2]);
        }
        if (t[CALL_T_MSG][0]) {
            lv_snprintf(d->place, sizeof d->place, "\"%s\"", t[CALL_T_MSG]);
            d->place_msg = 1;
        }
        if (t[CALL_T_SRC][0])
            (void)from_codeplug(e, d);  /* the station's name and place, MY as sent kept if not found */
        break;
    default: {                          /* YSF, M17: the callsigns; FreeDV's text */
        const char *s = t[CALL_T_DST];

        while (*s == '*')
            s++;
        lv_snprintf(d->caller, sizeof d->caller, "%s", t[CALL_T_SRC]);
        /* YSF's "**********" is everyone, as M17's "ALL" */
        lv_snprintf(d->dst, sizeof d->dst, "%s", t[CALL_T_DST][0] && !*s ? tr(STR_CALL_ALL) : t[CALL_T_DST]);
        if ((e->mode == CALL_YSF || e->mode == CALL_M17) && t[CALL_T_SRC][0])
            (void)from_codeplug(e, d);
        break;
    }
    }
    if (e->flags & CALL_CRYPT) {
        int n = lv_strlen(d->extra);

        lv_snprintf(d->extra + n, sizeof d->extra - n, tr(STR_CALL_ENC), n ? "  " : "");
    }
    from_lookup(e, d);
}

/* "0:12", "12:05", "1:02:03" */
static void duration(char *out, int size, uint32_t s)
{
    if (s >= 3600)
        lv_snprintf(out, size, "%lu:%02lu:%02lu", (unsigned long)(s / 3600),
                    (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
    else
        lv_snprintf(out, size, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}

static uint32_t now_ms(void)
{
    return xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* how long ago an entry was heard: "now", "12m", "3h05"; "-" for one of
 * an earlier start (no clock yet) */
static void ago(char *out, int size, const struct call_entry *e)
{
    struct settings s;
    uint32_t a;

    settings_get(&s);
    if (e->start != s.starts) {
        lv_snprintf(out, size, "-");
        return;
    }
    a = now_ms() / 1000 - e->at_s;
    if (a < 60)
        lv_snprintf(out, size, tr(STR_CALL_NOW));
    else if (a < 3600)
        lv_snprintf(out, size, "%lum", (unsigned long)(a / 60));
    else
        lv_snprintf(out, size, "%luh%02lu", (unsigned long)(a / 3600), (unsigned long)(a / 60 % 60));
}

/* "S7", "S9+20" */
static void s_units(char *out, int size, int db)
{
    if (db <= -128)
        lv_snprintf(out, size, "-");
    else if (db >= 0)
        lv_snprintf(out, size, db ? "S9+%d" : "S9", db);
    else
        lv_snprintf(out, size, "S%d", db <= -54 ? 0 : 9 + (db - 5) / 6);
}

/* a label's text, only if it changed (a new text redraws) */
static void set(lv_obj_t *l, const char *text)
{
    if (l && lv_strcmp(lv_label_get_text(l), text))
        lv_label_set_text(l, text);
}

static void set_colour(lv_obj_t *l, uint32_t rgb)
{
    if (l)
        lv_obj_set_style_text_color(l, ui_c(rgb), 0);
}

static void show(lv_obj_t *o, int on)
{
    if (!o)
        return;
    if (on)
        lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else
        lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

/* @l one line @w wide, cut with "..." (LVGL wraps a label without a height) */
static void one_line(lv_obj_t *l, int w)
{
    lv_obj_set_size(l, w, lv_font_get_line_height(lv_obj_get_style_text_font(l, 0)));
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
}

static void on_call_tap(lv_event_t *e)
{
    (void)e;
    call_ui_history_open();
}

/* the station page's question for @e's caller; when it was heard with it */
static int station_of(const struct call_entry *e, struct stn_open *o)
{
    struct settings s;
    struct desc d;

    if (e->mode == CALL_FDV)
        return 0;                       /* free text, no callsign of its own */
    caller_of(e, &o->q);
    if (!o->q.id && !o->q.call[0])
        return 0;
    settings_get(&s);
    describe(e, &d);
    o->h.have = 1;
    if (e->start == s.starts)
        o->h.ago_s = now_ms() / 1000 - e->at_s;
    o->h.hz = e->hz;
    lv_snprintf(o->h.mode, sizeof o->h.mode, "%s", mode_name(e->mode));
    lv_snprintf(o->h.text, sizeof o->h.text, "%s", d.dst);
    return 1;
}

static struct call_entry live;          /* the call on show, for its touch */
static int live_on;                     /* shown on the main screen */
static int now_on;                      /* @live is a call now, or one just over: shown or not */
static int now_active, now_net, now_sig;
static uint32_t now_len_s;

/* the call on show, held: its station (a tap opens the history) */
static int pick_live(intptr_t user, struct stn_open *o)
{
    (void)user;
    return live_on ? station_of(&live, o) : 0;
}

/* ------------------------------------------------------------ the line and the card */

/* The line: two, one on show at a time, never over anything else.
 *   SIDE  right of the S-meter (layout "call_side"), empty while
 *         receiving; the TX figures are there while sending:
 *           BD4ABC                  0:12
 *           Wang Wei  TG 46001
 *   HEAD  the scope's header, in place of its title, when the side is
 *         not on screen (the scope enlarged):
 *           PEAK  BD4ABC  Wang Wei  TG 46001  0:12   DMR  FIX  Grid
 * Neither while sending. */
enum { L_SIDE, L_HEAD, L_N };

static struct line {
    lv_obj_t *box, *caller, *name, *dst, *time, *mode;  /* SIDE: no mode */
} lines[L_N];

static lv_obj_t *line_side, *line_scope, *tx_row;

/* which line shows a call now: L_*, or -1 (sending) */
static int line_where(void)
{
    if (tx_row && !lv_obj_has_flag(tx_row, LV_OBJ_FLAG_HIDDEN))
        return -1;
    if (lines[L_SIDE].box && lv_obj_is_visible(line_side))
        return L_SIDE;
    return lines[L_HEAD].box ? L_HEAD : -1;
}

/* @on: the line where it goes (returned, -1 none), else neither; the
 * scope's title unless the header has the line */
static int show_line(int on)
{
    int w = on ? line_where() : -1;

    for (int i = 0; i < L_N; i++)
        show(lines[i].box, i == w);
    if (line_scope)
        ui_scope_show_title(line_scope, w != L_HEAD);
    return w;
}

static struct {
    lv_obj_t *box, *caller, *sub, *name, *place, *dst, *time, *extra, *rx;
} card;

void call_ui_attach(lv_obj_t *screen)
{
    lv_obj_t *sc = ui_layout_find("scope"), *row, *o;
    struct line *l;

    lv_memzero(lines, sizeof lines);
    lv_memzero(&card, sizeof card);
    stn_sending_also(stn_own_sending);
    stn_ui_heard_from(stn_heard_fill);  /* what ShackBox remembers of a station, for its page */
    line_side = ui_layout_find("call_side");
    line_scope = sc;
    tx_row = ui_layout_find("tx_row");
    if (line_side) {                    /* SIDE: two rows */
        int w = lv_obj_get_width(line_side), h = lv_obj_get_height(line_side);

        l = &lines[L_SIDE];
        o = l->box = ui_box(line_side, 0, 0, w, h);
        lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(o, on_call_tap, LV_EVENT_CLICKED, 0);
        stn_touch(o, STN_HOLD, pick_live, 0);
        l->caller = ui_text(o, &ui_font_bold_16, UI_FG, "");
        one_line(l->caller, w - 44);
        l->time = ui_text(o, &ui_font_semi_14, UI_GREEN, "");
        lv_obj_align(l->time, LV_ALIGN_TOP_RIGHT, 0, 1);
        row = ui_box(o, 0, 21, w, h - 21);  /* cut at the screen's edge */
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 8, 0);
        l->name = ui_text(row, &ui_font_semi_14, UI_FG, "");
        l->dst = ui_text(row, &ui_font_semi_14, UI_CYAN, "");
        show(o, 0);
    }
    if (sc) {                           /* HEAD: one row, in the header's middle */
        lv_obj_t *mid = ui_scope_middle(sc);
        int w = lv_obj_get_width(mid);

        l = &lines[L_HEAD];
        o = l->box = ui_box(mid, 0, 0, w, UI_SCOPE_HEAD_H);
        lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(o, on_call_tap, LV_EVENT_CLICKED, 0);
        stn_touch(o, STN_HOLD, pick_live, 0);
        row = ui_box(o, 0, 0, w - 64, UI_SCOPE_HEAD_H);     /* the mode at the right end */
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 8, 0);
        l->caller = ui_text(row, &ui_font_semi_12, UI_FG, "");
        l->name = ui_text(row, &ui_font_semi_10, UI_FG, "");
        l->dst = ui_text(row, &ui_font_semi_10, UI_CYAN, "");
        l->time = ui_text(row, &ui_font_semi_10, UI_GREEN, "");
        l->mode = ui_text(o, &ui_font_semi_10, UI_DIM, "");
        lv_obj_align(l->mode, LV_ALIGN_RIGHT_MID, 0, 0);
        show(o, 0);
    }
    if (sc) {                           /* over the top of the scope */
        lv_area_t a;

        lv_obj_update_layout(sc);
        lv_obj_get_coords(sc, &a);
        o = card.box = ui_box(screen, 3, a.y1 + 2, LV_HOR_RES - 6, 68);
        ui_panel_style(o, 8, UI_PANEL, UI_PANEL_HI, 0x2E6E86);
        lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(o, on_call_tap, LV_EVENT_CLICKED, 0);
        stn_touch(o, STN_HOLD, pick_live, 0);
        card.caller = ui_text(o, &ui_font_bold_28, UI_FG, "");
        lv_obj_set_pos(card.caller, 12, 4);
        card.sub = ui_text(o, &ui_font_semi_12, UI_DIM, "");
        lv_obj_set_pos(card.sub, 12, 46);
        card.name = ui_text(o, &ui_font_bold_16, UI_FG, "");
        lv_obj_set_pos(card.name, 172, 8);
        card.place = ui_text(o, &ui_font_semi_12, UI_DIM, "");
        lv_obj_set_pos(card.place, 172, 30);
        one_line(card.place, 170);
        card.dst = ui_text(o, &ui_font_semi_14, UI_CYAN, "");
        lv_obj_align(card.dst, LV_ALIGN_TOP_RIGHT, -12, 6);
        card.extra = ui_text(o, &ui_font_semi_12, UI_DIM, "");
        lv_obj_align(card.extra, LV_ALIGN_TOP_RIGHT, -12, 28);
        card.time = ui_text(o, &ui_font_semi_14, UI_GREEN, "");
        lv_obj_set_pos(card.time, 356, 26);
        card.rx = ui_text(o, &ui_font_bold_16, UI_GREEN, tr(STR_CALL_RX));
        lv_obj_align(card.rx, LV_ALIGN_BOTTOM_RIGHT, -12, -4);
        show(o, 0);
    }
}

static void update_line(struct line *l, const struct call_entry *e, const struct desc *d, const char *t)
{
    set(l->caller, d->caller);
    set_colour(l->caller, UI_FG);
    set(l->name, d->place_msg ? d->place : d->name);
    set_colour(l->name, d->place_msg ? UI_AMBER : UI_FG);
    set(l->dst, d->dst[0] ? d->dst : "");
    set_colour(l->dst, UI_CYAN);
    set(l->time, t);
    set(l->mode, mode_name(e->mode));
}

static void update_card(const struct call_entry *e, const struct desc *d, const char *t, int active)
{
    (void)e;
    set(card.caller, d->caller);
    set(card.sub, d->sub);
    set(card.name, d->name);
    set(card.place, d->place);
    set_colour(card.place, d->place_msg ? UI_AMBER : UI_DIM);
    if (lv_obj_get_style_text_font(card.place, 0) != (d->place_msg ? &ui_font_semi_14 : &ui_font_semi_12)) {
        lv_obj_set_style_text_font(card.place, d->place_msg ? &ui_font_semi_14 : &ui_font_semi_12, 0);
        one_line(card.place, lv_obj_get_width(card.place));
    }
    set(card.dst, e->mode == CALL_DSTAR ? "" : d->dst);         /* D-STAR: UR is in sub */
    set(card.extra, d->extra);
    set(card.time, t);
    show(card.rx, active);
    /* the caller's callsign may be long: the name and place after it */
    lv_obj_update_layout(card.caller);
    {
        int x = 12 + lv_obj_get_width(card.caller) + 14;

        x = x < 172 ? 172 : x;
        lv_obj_set_x(card.name, x);
        lv_obj_set_x(card.place, x);
        one_line(card.place, 350 - x > 60 ? 350 - x : 60);     /* to the time */
    }
}

/* ------------------------------------------------------------ settings */

int call_ui_show(void)
{
    struct settings s;

    settings_get(&s);
    return s.call_show < CALL_SHOW_N ? s.call_show : CALL_SHOW_OFF;
}

void call_ui_set_show(int v)
{
    struct settings s;

    settings_get(&s);
    s.call_show = (uint8_t)v;
    settings_set(&s);
}

const char *call_ui_show_name(int v)
{
    static const uint16_t names[CALL_SHOW_N] = { STR_CALL_OFF, STR_CALL_LINE, STR_CALL_CARD };

    return v >= 0 && v < CALL_SHOW_N ? tr_id(names[v]) : "?";
}

/* ------------------------------------------------------------ the history pages */

static struct {
    lv_obj_t *root;                     /* the page open, 0 when none */
    int detail;                         /* the details page, else the list */
    int dash;                           /* the DV dashboard */
    int from_dash;                      /* the list was opened from it: back to it */
    int sel, top;                       /* the list: the entry chosen, the first shown */
    TickType_t clear_at;                /* CLEAR touched once, then (0: not) */
    int want;                           /* the page to go to: W_* (W_STAY: none) */
    lv_obj_t *title, *count, *keys;
    struct {
        lv_obj_t *box, *ago, *mode, *caller, *name, *dst, *len;
        int name_x;
    } row[ROWS];
    /* the details page */
    lv_obj_t *caller, *name, *place, *k[7], *v[7];
    /* the dashboard */
    lv_obj_t *edge, *none, *state, *mode, *dst, *time, *flag, *sig, *bar;
    struct { lv_obj_t *ago, *mode, *flag, *caller, *name, *dst; int shown; } heard[DASH_ROWS];
} pg;

/* the history's row held, its STATION key, the details' callsign */
static int pick_row(intptr_t r, struct stn_open *o)
{
    struct call_entry e;

    return call_log_get(pg.top + (int)r, &e) ? station_of(&e, o) : 0;
}

static int pick_sel(intptr_t user, struct stn_open *o)
{
    struct call_entry e;

    (void)user;
    return call_log_get(pg.sel, &e) ? station_of(&e, o) : 0;
}

static void page_close(void)
{
    if (pg.root)
        lv_obj_delete(pg.root);
    pg.root = 0;
    pg.dash = 0;
}

/* the dashboard's caller: the call now, else the last one */
static int pick_dash(intptr_t user, struct stn_open *o)
{
    struct call_entry e;

    (void)user;
    return now_on ? station_of(&live, o) : call_log_get(0, &e) ? station_of(&e, o) : 0;
}

/* a row of its last heard: @r from the top, as shown */
static int pick_heard(intptr_t r, struct stn_open *o)
{
    struct call_entry e;

    return pg.heard[r].shown >= 0 && call_log_get(pg.heard[r].shown, &e) ? station_of(&e, o) : 0;
}

/* the one-touch entry card (qso_entry.c) for the row chosen: its call, the
 * frequency and mode it was heard on, the DV kind as the submode; keys
 * nothing. The GUI task's (the history page is). */
static void log_sel(void)
{
    struct call_entry e;
    struct qso_draft d;

    if (!call_log_get(pg.sel, &e))
        return;
    qso_draft_init(&d);
    d.hz = e.hz;
    d.mode = radio_of(e.mode);
    d.path = call_path_of(&e, shift_on(&e));    /* the call's, not the radio's now */
    lv_snprintf(d.call, sizeof d.call, "%s", e.text[CALL_T_SRC]);
    qso_offer(&d);
}

static void page_build(int detail);

/* Going to another page waits for the next update: a touch's handler must
 * not delete the key or row it runs for (LVGL is still using it). */
enum { W_STAY, W_LIST, W_DETAIL, W_CLOSE, W_DASH };

static void dash_build(void);
static void dash_update(void);

static void go(int where)
{
    pg.want = where;
}

static void list_move(int by)
{
    int n = call_log_count();

    pg.sel += by;
    if (pg.sel >= n)
        pg.sel = n - 1;
    if (pg.sel < 0)
        pg.sel = 0;
    if (pg.sel < pg.top)
        pg.top = pg.sel;
    if (pg.sel >= pg.top + ROWS)
        pg.top = pg.sel - ROWS + 1;
}

static void on_key(int i)
{
    if (pg.dash) {                      /* HISTORY  ...  STATION  BACK */
        if (i == 0) {
            pg.sel = pg.top = 0;
            pg.from_dash = 1;
            go(W_LIST);
        } else if (i == 4) {
            stn_pick_open(pick_dash, 0);
        } else if (i == 5) {
            go(W_CLOSE);
        }
        return;
    }
    if (i == 4) {                       /* STATION: the one chosen */
        stn_pick_open(pick_sel, 0);
        return;
    }
    if (i == 2 && call_log_count()) {   /* LOG: the chosen call into the one-touch entry card */
        log_sel();
        return;
    }
    if (pg.detail) {                    /* <  >  LOG  ...  STATION  BACK */
        if (i == 0)
            list_move(-1);
        else if (i == 1)
            list_move(1);
        else if (i == 5)
            go(W_LIST);
        return;
    }
    switch (i) {                        /* up  down  LOG  CLEAR  STATION  BACK */
    case 0: list_move(-1); break;
    case 1: list_move(1); break;
    case 3:
        if (pg.clear_at && xTaskGetTickCount() - pg.clear_at < pdMS_TO_TICKS(CLEAR_MS)) {
            call_log_clear();
            pg.sel = pg.top = 0;
            pg.clear_at = 0;
        } else {
            pg.clear_at = xTaskGetTickCount();  /* a second touch clears */
        }
        break;
    case 5: go(pg.from_dash ? W_DASH : W_CLOSE); break;
    default: break;
    }
}

static void on_row(lv_event_t *e)
{
    int i = pg.top + (int)(intptr_t)lv_event_get_user_data(e);

    if (i >= call_log_count())
        return;
    if (i == pg.sel)
        go(W_DETAIL);                   /* a second touch: its details */
    else
        pg.sel = i;
}

/* the page's frame: everything under the status bar, a title bar, the
 * soft keys */
static lv_obj_t *frame(void)
{
    lv_obj_t *root = ui_box(lv_layer_top(), 0, 0, LV_HOR_RES, LV_VER_RES), *body, *bar;

    body = ui_box(root, 0, 23, LV_HOR_RES, LV_VER_RES - 23);
    lv_obj_set_style_bg_opa(body, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(body, ui_c(UI_BG0), 0);
    lv_obj_add_flag(body, LV_OBJ_FLAG_CLICKABLE);       /* touches stop here */
    bar = ui_box(root, 0, 23, LV_HOR_RES, 22);
    ui_panel_style(bar, 0, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    pg.title = ui_text(bar, &ui_font_bold_16, UI_FG, tr(STR_CALL_RX_HISTORY));
    lv_obj_align(pg.title, LV_ALIGN_CENTER, 0, 0);
    pg.count = ui_text(bar, &ui_font_semi_12, UI_DIM, "");
    lv_obj_align(pg.count, LV_ALIGN_RIGHT_MID, -10, 0);
    pg.keys = ui_softkeys_create(root, 6, on_key);
    return root;
}

static lv_obj_t *cell(lv_obj_t *parent, const lv_font_t *font, uint32_t rgb, int x, int w)
{
    lv_obj_t *l = ui_text(parent, font, rgb, "");

    one_line(l, w);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, x, 0);
    return l;
}

/* the columns: x and width */
enum { C_AGO = 6, C_MODE = 44, C_CALLER = 110, C_NAME = 220, C_DST = 352, C_LEN = 436 };

static void on_dash_tap(lv_event_t *e)
{
    (void)e;
    go(W_DASH);
}

static void page_build(int detail)
{
    lv_obj_t *l;

    page_close();
    lv_memzero(&pg.row, sizeof pg.row);
    pg.root = frame();
    pg.detail = detail;
    pg.want = W_STAY;
    pg.clear_at = 0;
    if (!detail) {
        l = ui_text(lv_obj_get_parent(pg.title), &ui_font_semi_12, UI_CYAN, tr(STR_CALL_DASH_KEY));
        lv_obj_align(l, LV_ALIGN_LEFT_MID, 10, 0);
        lv_obj_add_flag(l, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(l, 10);
        lv_obj_add_event_cb(l, on_dash_tap, LV_EVENT_CLICKED, 0);
    }
    if (!detail) {
        static const struct { uint16_t name; int x; } heads[] = {
            { STR_CALL_AGO, C_AGO }, { STR_CALL_MODE, C_MODE }, { STR_CALL_CALLER, C_CALLER },
            { STR_CALL_NAME_MESSAGE, C_NAME }, { STR_CALL_TO, C_DST }, { STR_CALL_LEN, C_LEN },
        };

        for (unsigned i = 0; i < sizeof heads / sizeof heads[0]; i++) {
            l = ui_text(pg.root, &ui_font_semi_12, UI_DIM, tr_id(heads[i].name));
            lv_obj_set_pos(l, heads[i].x, 48);
        }
        for (int r = 0; r < ROWS; r++) {
            lv_obj_t *b = ui_box(pg.root, 0, 64 + r * 24, LV_HOR_RES, 24);

            lv_obj_set_style_bg_color(b, ui_c(0x1C3A5A), 0);
            lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(b, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)r);
            stn_touch(b, STN_HOLD, pick_row, r);
            pg.row[r].box = b;
            pg.row[r].name_x = C_NAME;
            pg.row[r].ago = cell(b, &ui_font_semi_14, UI_DIM, C_AGO, C_MODE - C_AGO - 4);
            pg.row[r].mode = cell(b, &ui_font_semi_14, UI_CYAN, C_MODE, C_CALLER - C_MODE - 4);
            pg.row[r].caller = cell(b, &ui_font_bold_16, UI_FG, C_CALLER, C_NAME - C_CALLER - 4);
            pg.row[r].name = cell(b, &ui_font_semi_14, UI_FG, C_NAME, C_DST - C_NAME - 6);
            pg.row[r].dst = cell(b, &ui_font_semi_14, UI_FG, C_DST, C_LEN - C_DST - 4);
            pg.row[r].len = cell(b, &ui_font_semi_14, UI_DIM, C_LEN, LV_HOR_RES - C_LEN - 4);
        }
        ui_softkeys_set(pg.keys, 0, "\xE2\x96\xB2", 0, false);    /* up */
        ui_softkeys_set(pg.keys, 1, "\xE2\x96\xBC", 0, false);    /* down */
        ui_softkeys_font(pg.keys, 0, &ui_font_bold_28);
        ui_softkeys_font(pg.keys, 1, &ui_font_bold_28);
        ui_softkeys_set(pg.keys, 2, tr(STR_QSO_LOG), 0, false);  /* the row double-tapped still opens DETAIL */
        ui_softkeys_set(pg.keys, 3, tr(STR_CALL_CLEAR), 0, false);
        ui_softkeys_set(pg.keys, 4, tr(STR_STN_INFO_KEY), 0, false);
        ui_softkeys_return(pg.keys, 5);       /* BACK */
    } else {
        pg.caller = ui_text(pg.root, &ui_font_bold_28, UI_FG, "");
        lv_obj_set_pos(pg.caller, 12, 52);
        stn_touch(pg.caller, STN_TAP, pick_sel, 0);
        pg.name = ui_text(pg.root, &ui_font_bold_16, UI_FG, "");
        lv_obj_set_pos(pg.name, 200, 54);
        pg.place = ui_text(pg.root, &ui_font_semi_12, UI_DIM, "");
        lv_obj_set_pos(pg.place, 200, 76);
        one_line(pg.place, LV_HOR_RES - 210);
        for (int i = 0; i < 7; i++) {
            pg.k[i] = ui_text(pg.root, &ui_font_semi_14, UI_DIM, "");
            lv_obj_set_pos(pg.k[i], 12, 96 + i * 19);
            pg.v[i] = ui_text(pg.root, &ui_font_semi_14, UI_FG, "");
            lv_obj_set_pos(pg.v[i], 92, 96 + i * 19);
            one_line(pg.v[i], LV_HOR_RES - 104);
        }
        ui_softkeys_set(pg.keys, 0, "\xE2\x97\x80", 0, false);    /* the newer */
        ui_softkeys_set(pg.keys, 1, "\xE2\x96\xB6", 0, false);    /* the older */
        ui_softkeys_font(pg.keys, 0, &ui_font_bold_28);
        ui_softkeys_font(pg.keys, 1, &ui_font_bold_28);
        ui_softkeys_set(pg.keys, 4, tr(STR_STN_INFO_KEY), 0, false);
        ui_softkeys_set(pg.keys, 2, tr(STR_QSO_LOG), 0, false);  /* this call into the entry card */
        ui_softkeys_set(pg.keys, 3, "", 0, false);
        ui_softkeys_enable(pg.keys, 3, false);
        ui_softkeys_return(pg.keys, 5);       /* BACK */
    }
}

/* row @r's name after its caller: a long call with its mark ("S? VE3ABC/MOB")
 * is shown whole, and the name starts further right in that row */
static void name_after(int r, const char *caller)
{
    lv_point_t p;
    int x;

    lv_text_get_size(&p, caller, &ui_font_bold_16, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    x = LV_CLAMP(C_NAME, C_CALLER + p.x + 8, C_DST - 46);
    if (x == pg.row[r].name_x)
        return;
    pg.row[r].name_x = x;
    lv_obj_set_width(pg.row[r].caller, x - C_CALLER - 4);
    lv_obj_set_width(pg.row[r].name, C_DST - x - 6);
    lv_obj_set_x(pg.row[r].name, x);
}

static void list_update(void)
{
    char text[32];
    int n = call_log_count();

    if (pg.sel >= n)
        pg.sel = n ? n - 1 : 0;
    if (pg.top > pg.sel)
        pg.top = pg.sel;
    lv_snprintf(text, sizeof text, n ? "%d / %d" : tr(STR_CALL_NONE), pg.sel + 1, n);
    set(pg.count, text);
    for (int r = 0; r < ROWS; r++) {
        struct call_entry e;
        struct desc d;
        int i = pg.top + r;

        if (!call_log_get(i, &e)) {
            show(pg.row[r].box, 0);
            continue;
        }
        show(pg.row[r].box, 1);
        describe(&e, &d);
        lv_obj_set_style_bg_opa(pg.row[r].box, i == pg.sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
        ago(text, sizeof text, &e);
        set(pg.row[r].ago, text);
        set(pg.row[r].mode, mode_name(e.mode));
        {                                 /* a NEEDED mark before the call (needed.h) */
            char mk[8], us[3], disp[48];
            struct needed_extra nx;
            const char *who = d.caller[0] ? d.caller : "?";
            lv_memzero(&nx, sizeof nx);
            needed_who(&nx, who, us);
            needed_mark(who, qso_needed_band(e.hz), needed_dv_mode(e.mode), NULL,
                        qso_needed_path(qso_path_prop(call_path_of(&e, shift_on(&e)))), &nx, mk, sizeof mk);
            lv_snprintf(disp, sizeof disp, "%s%s", mk, who);
            set(pg.row[r].caller, disp);
            name_after(r, disp);
        }
        set(pg.row[r].name, d.place_msg ? d.place : d.name);
        set_colour(pg.row[r].name, d.place_msg ? UI_AMBER : UI_FG);
        set(pg.row[r].dst, d.dst);
        duration(text, sizeof text, e.len_s);
        set(pg.row[r].len, text);
    }
    {
        int armed = pg.clear_at && xTaskGetTickCount() - pg.clear_at < pdMS_TO_TICKS(CLEAR_MS);

        ui_softkeys_set(pg.keys, 3, armed ? tr(STR_CALL_CLEAR_2) : tr(STR_CALL_CLEAR), 0, armed);
    }
}

static void detail_update(void)
{
    struct call_entry e;
    struct desc d;
    char text[64], t2[16];
    int k = 0;

    if (!call_log_get(pg.sel, &e)) {
        go(W_LIST);                     /* cleared meanwhile */
        return;
    }
    describe(&e, &d);
    lv_snprintf(text, sizeof text, tr(STR_CALL_RX_HISTORY_2), pg.sel + 1, call_log_count());
    set(pg.title, text);
    set(pg.caller, d.caller[0] ? d.caller : "?");
    set(pg.name, d.name);
    set(pg.place, d.place_msg ? "" : d.place);
    lv_obj_update_layout(pg.caller);
    {
        int x = 12 + lv_obj_get_width(pg.caller) + 16;

        lv_obj_set_x(pg.name, x < 200 ? 200 : x);
        lv_obj_set_x(pg.place, x < 200 ? 200 : x);
    }
#define ROW(key, ...) do { if (k < 7) { set(pg.k[k], key); \
        lv_snprintf(text, sizeof text, __VA_ARGS__); set(pg.v[k], text); k++; } } while (0)
    ROW(tr(STR_CALL_MODE_2), "%s%s%s", mode_name(e.mode), d.extra[0] ? "   " : "", d.extra);
    if (e.have_ids)
        ROW(tr(STR_CALL_ID_2), "%lu", (unsigned long)e.src);
    if (e.mode == CALL_DSTAR) {
        ROW(tr(STR_CALL_TO_2), "%s", e.text[CALL_T_DST]);
        if (e.text[CALL_T_RPT1][0])
            ROW(tr(STR_CALL_VIA), "%s  %s", e.text[CALL_T_RPT1], e.text[CALL_T_RPT2]);
        if (e.text[CALL_T_MSG][0])
            ROW(tr(STR_CALL_MESSAGE), "%s", e.text[CALL_T_MSG]);
    } else {
        ROW(tr(STR_CALL_TO_2), "%s%s", d.dst, !e.have_ids ? "" : e.flags & CALL_ALL ? tr(STR_CALL_ALL_2) :
                                 e.flags & CALL_GROUP ? tr(STR_CALL_GROUP) : tr(STR_CALL_PRIVATE));
    }
    ROW(tr(STR_CALL_FREQ), "%lu.%06lu MHz", (unsigned long)(e.hz / 1000000), (unsigned long)(e.hz % 1000000));
    ago(t2, sizeof t2, &e);
    duration(text, sizeof text, e.len_s);
    {
        char len[16];

        lv_snprintf(len, sizeof len, "%s", text);
        ROW(tr(STR_CALL_TIME), tr(STR_CALL_LASTED), t2, t2[0] == '-' || !lv_strcmp(t2, "now") ? "" : tr(STR_CALL_AGO_2), len);
    }
    s_units(t2, sizeof t2, e.sig_db);
    ROW(tr(STR_CALL_SIGNAL), "%s", t2);
#undef ROW
    for (; k < 7; k++) {
        set(pg.k[k], "");
        set(pg.v[k], "");
    }
}

/* ------------------------------------------------------------ the DV dashboard
 *
 *  +------------------------------------------------------+
 *  | DMR  TS1 . CC1                               ON AIR  |
 *  | BD4ABC            Wang Wei                           |
 *  |                   [flag] Nanjing, Jiangsu, China      |
 *  | TG 46001                        S9+10 ======    0:12  |
 *  +------------------------------------------------------+
 *    2m  DMR     [flag] VA3BPF   Rick            TG 3
 *    ... */

enum { D_X = 14, D_NAME_X = 236, D_W = 468, D_H = 106, D_BAR_W = 104 };

static LV_ATTRIBUTE_MEM_ALIGN uint16_t dash_px[DASH_ROWS + 1][FLAG_W * FLAG_H];
static lv_image_dsc_t dash_flag[DASH_ROWS + 1];

static lv_obj_t *flag_box(lv_obj_t *parent, int k, int x, int y)
{
    lv_obj_t *o = lv_image_create(parent);

    dash_flag[k] = (lv_image_dsc_t){
        .header = { .magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = FLAG_W, .h = FLAG_H,
                    .stride = FLAG_W * 2 },
        .data_size = sizeof dash_px[k], .data = (const uint8_t *)dash_px[k],
    };
    lv_image_set_src(o, &dash_flag[k]);
    lv_obj_set_pos(o, x, y);
    show(o, 0);
    return o;
}

/* the country @call stands for: its flag in @o (hidden: not a call), 1 shown */
static int flag_set(lv_obj_t *o, int k, const char *call)
{
    static int8_t was[DASH_ROWS + 1];
    static int of[DASH_ROWS + 1];
    struct call_place at;

    if (!call[0] || !call_place(call, NULL, &at)) {
        show(o, 0);
        return 0;
    }
    if (!was[k] || of[k] != at.flag) {
        flag_draw(at.flag, dash_px[k]);
        lv_obj_invalidate(o);
        was[k] = 1;
        of[k] = at.flag;
    }
    show(o, 1);
    return 1;
}

/* 1: the large font has every character of @s, and it fits */
static int large_ok(const char *s)
{
    for (const char *p = s; *p; p++)
        if (!(*p >= '0' && *p <= '9') && !(*p >= 'A' && *p <= 'Z') && *p != '/' && *p != '-' && *p != ' ' && *p != '?')
            return 0;
    return lv_text_get_width(s, lv_strlen(s), &ui_font_call_46, 0) <= D_NAME_X - D_X - 8;
}

static void dash_build(void)
{
    lv_obj_t *o;

    page_close();
    pg.root = frame();
    pg.dash = 1;
    pg.detail = 0;
    pg.from_dash = 0;
    set(pg.title, tr(STR_CALL_DASH));

    o = ui_box(pg.root, 6, 49, D_W, D_H);
    ui_panel_style(o, 8, UI_PANEL, UI_PANEL_HI, UI_EDGE);
    lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
    stn_touch(o, STN_TAP, pick_dash, 0);
    pg.edge = ui_box(o, 3, 10, 4, D_H - 20);
    lv_obj_set_style_bg_opa(pg.edge, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(pg.edge, 2, 0);
    pg.mode = ui_text(o, &ui_font_bold_16, UI_CYAN, "");
    lv_obj_set_pos(pg.mode, D_X, 5);
    pg.state = ui_text(o, &ui_font_bold_16, UI_GREEN, "");
    lv_obj_align(pg.state, LV_ALIGN_TOP_RIGHT, -12, 5);
    pg.none = ui_text(o, &ui_font_bold_16, UI_DIM, "");
    lv_obj_align(pg.none, LV_ALIGN_CENTER, 0, 0);
    pg.caller = ui_text(o, &ui_font_bold_28, UI_FG, "");
    one_line(pg.caller, D_NAME_X - D_X - 8);
    pg.name = ui_text(o, &ui_font_bold_18, UI_FG, "");
    lv_obj_set_pos(pg.name, D_NAME_X, 32);
    one_line(pg.name, D_W - D_NAME_X - 10);
    pg.flag = flag_box(o, DASH_ROWS, D_NAME_X, 58);
    pg.place = ui_text(o, &ui_font_semi_14, UI_DIM, "");
    lv_obj_set_pos(pg.place, D_NAME_X, 55);
    pg.dst = ui_text(o, &ui_font_bold_16, UI_CYAN, "");
    lv_obj_set_pos(pg.dst, D_X, D_H - 26);
    one_line(pg.dst, D_NAME_X - D_X - 8);
    pg.sig = ui_text(o, &ui_font_semi_14, UI_DIM, "");
    lv_obj_set_pos(pg.sig, D_NAME_X, D_H - 25);
    pg.bar = lv_bar_create(o);
    lv_obj_set_size(pg.bar, D_BAR_W, 8);
    lv_obj_set_pos(pg.bar, D_NAME_X + 52, D_H - 20);
    lv_bar_set_range(pg.bar, -54, 60);
    lv_obj_set_style_radius(pg.bar, 2, 0);
    lv_obj_set_style_radius(pg.bar, 2, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(pg.bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(pg.bar, ui_c(UI_KEY), 0);
    lv_obj_set_style_bg_opa(pg.bar, LV_OPA_COVER, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(pg.bar, ui_c(UI_GREEN), LV_PART_INDICATOR);
    pg.time = ui_text(o, &ui_font_bold_18, UI_FG, "");
    lv_obj_align(pg.time, LV_ALIGN_BOTTOM_RIGHT, -12, -5);

    for (int r = 0; r < DASH_ROWS; r++) {
        o = ui_box(pg.root, 6, 158 + r * 19, D_W, 19);
        lv_obj_add_flag(o, LV_OBJ_FLAG_CLICKABLE);
        stn_touch(o, STN_TAP, pick_heard, r);
        pg.heard[r].shown = -1;
        pg.heard[r].ago = cell(o, &ui_font_semi_12, UI_DIM, 8, 40);
        pg.heard[r].mode = cell(o, &ui_font_semi_12, UI_CYAN, 52, 58);
        pg.heard[r].flag = flag_box(o, r, 114, 4);
        pg.heard[r].caller = cell(o, &ui_font_bold_16, UI_FG, 136, 98);
        pg.heard[r].name = cell(o, &ui_font_semi_14, UI_FG, D_NAME_X, 128);
        pg.heard[r].dst = cell(o, &ui_font_semi_14, UI_DIM, 368, 96);
    }
    ui_softkeys_set(pg.keys, 0, tr(STR_RADIO_HISTORY), 0, false);
    for (int i = 1; i < 4; i++) {
        ui_softkeys_set(pg.keys, i, "", 0, false);
        ui_softkeys_enable(pg.keys, i, false);
    }
    ui_softkeys_set(pg.keys, 4, tr(STR_STN_INFO_KEY), 0, false);
    ui_softkeys_return(pg.keys, 5);
}

static void dash_update(void)
{
    struct call_entry e;
    struct desc d;
    const lv_font_t *font;
    char t[48], t2[16];
    int have = now_on || call_log_get(0, &e), from = now_active ? 0 : 1, net, text, w;

    if (now_on)
        e = live;
    /* the caller */
    text = now_active ? UI_FG : UI_DIM;
    if (!have) {
        lv_memzero(&e, sizeof e);
        lv_memzero(&d, sizeof d);
    } else {
        describe(&e, &d);
    }
    lv_obj_set_style_bg_color(pg.edge, ui_c(now_active ? UI_GREEN : UI_KEY), 0);
    set(pg.mode, "");
    if (have) {
        lv_snprintf(t, sizeof t, "%s%s%s", mode_name(e.mode), d.extra[0] ? "   " : "", d.extra);
        set(pg.mode, t);
    }
    net = now_on ? now_net : 0;
    if (!have)
        set(pg.state, "");
    else if (now_active)
        set(pg.state, net ? tr(STR_CALL_DASH_NET) : tr(STR_CALL_DASH_AIR));
    else if (now_on)
        set(pg.state, tr(STR_CALL_NOW));
    else {
        ago(t, sizeof t, &e);
        set(pg.state, t);
    }
    set_colour(pg.state, now_active ? UI_GREEN : UI_DIM);
    font = d.caller[0] && large_ok(d.caller) ? &ui_font_call_46 : &ui_font_bold_28;
    if (lv_obj_get_style_text_font(pg.caller, 0) != font) {
        lv_obj_set_style_text_font(pg.caller, font, 0);
        one_line(pg.caller, D_NAME_X - D_X - 8);
    }
    lv_obj_set_pos(pg.caller, D_X, font == &ui_font_call_46 ? 34 : 38);
    set(pg.caller, !have ? "" : d.caller[0] ? d.caller : "?");
    set_colour(pg.caller, text);
    set(pg.name, have ? d.name : "");
    set_colour(pg.name, text);
    w = have && flag_set(pg.flag, DASH_ROWS, d.caller) ? FLAG_W + 8 : 0;
    if (!have)
        show(pg.flag, 0);
    set(pg.none, have ? "" : tr(STR_CALL_DASH_NONE));
    set(pg.place, have ? d.place : "");
    set_colour(pg.place, have && d.place_msg ? UI_AMBER : UI_DIM);
    lv_obj_set_y(pg.place, have && d.name[0] ? 55 : 42);        /* no name: in the middle */
    lv_obj_set_y(pg.flag, have && d.name[0] ? 58 : 45);
    lv_obj_set_x(pg.place, D_NAME_X + w);
    one_line(pg.place, D_W - D_NAME_X - w - 10);
    set(pg.dst, have ? d.dst : "");
    set_colour(pg.dst, now_active ? UI_CYAN : UI_DIM);
    /* the signal: a call off the air alone */
    show(pg.bar, now_active && !net && now_sig > -128);
    if (now_active && !net && now_sig > -128) {
        s_units(t2, sizeof t2, now_sig);
        set(pg.sig, t2);
        lv_bar_set_value(pg.bar, now_sig, LV_ANIM_OFF);
    } else {
        set(pg.sig, "");
    }
    if (have) {
        duration(t2, sizeof t2, now_on ? now_len_s : e.len_s);
        set(pg.time, t2);
    } else {
        set(pg.time, "");
    }
    set_colour(pg.time, text);

    /* the last heard, without the one above */
    for (int r = 0; r < DASH_ROWS; r++) {
        int is = have && call_log_get(from + r, &e);

        pg.heard[r].shown = is ? from + r : -1;
        if (!is) {
            set(pg.heard[r].ago, "");
            set(pg.heard[r].mode, "");
            set(pg.heard[r].caller, "");
            set(pg.heard[r].name, "");
            set(pg.heard[r].dst, "");
            show(pg.heard[r].flag, 0);
            continue;
        }
        describe(&e, &d);
        ago(t, sizeof t, &e);
        set(pg.heard[r].ago, t);
        set(pg.heard[r].mode, mode_name(e.mode));
        set(pg.heard[r].caller, d.caller[0] ? d.caller : "?");
        set(pg.heard[r].name, d.place_msg ? d.place : d.name);
        set_colour(pg.heard[r].name, d.place_msg ? UI_AMBER : UI_FG);
        set(pg.heard[r].dst, d.dst);
        flag_set(pg.heard[r].flag, r, d.caller);
    }
}

/* at the next update (the FUNC popup's tile asks from its own touch) */
void call_ui_history_open(void)
{
    pg.want = W_LIST;
    pg.sel = pg.top = 0;
    pg.from_dash = 0;
}

void call_ui_dash_open(void)
{
    pg.want = W_DASH;
}

int call_ui_input(const struct input_event *e)
{
    if (!pg.root)
        return 0;
    if (e->type == INPUT_DIAL && pg.dash)
        return 0;                       /* the dashboard: the radio's, as on the main screen */
    if (e->type == INPUT_DIAL && e->id == DIAL_MAIN) {
        static int counts;              /* a step a detent (4 counts) */

        counts += e->value;
        if (counts / 4)
            list_move(counts / 4);
        counts %= 4;
        return 1;
    }
    if (e->type == INPUT_KEY && e->id == KEY_EXIT) {
        if (ui_popup_is_open())
            return 0;                   /* the station page over this one: EXIT is its (radio_ui.c) */
        if (e->value)
            go(pg.dash ? W_CLOSE : pg.detail ? W_LIST : pg.from_dash ? W_DASH : W_CLOSE);
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------ the update */

#ifdef SBX_FREEDV
/* FreeDV's text: shown this long after it came */
#define FDV_TEXT_MS 60000

void call_ui_fdv(int on)
{
    static char snr[16], mode[16], heard[FDV_TEXT_LEN];
    uint32_t heard_ms;
    static uint32_t sync_ms;            /* when it was last in sync */
    int sync = fdv_status.sync;
    uint32_t now = now_ms();

    const char *text;
    struct line *l;
    int w;

    if (!on)
        return;
    if (card.box && !lv_obj_has_flag(card.box, LV_OBJ_FLAG_HIDDEN))
        return;                         /* CARD: a call with the text on show */
    /* shown, as a DV call's, only while in sync and HOLD_MS after; else
     * call_ui_update() hid it and the scope's title is back */
    if (sync)
        sync_ms = now;
    else if (!sync_ms || now - sync_ms >= HOLD_MS)
        return;
    if ((w = show_line(1)) < 0)
        return;
    l = &lines[w];
    fdv_text_copy(&fdv_status, heard, &heard_ms);  /* whole, never torn by the voc task (#107) */
    text = heard[0] && now - heard_ms < FDV_TEXT_MS ? heard : "";
    lv_snprintf(snr, sizeof snr, tr(STR_CALL_FDV_SNR), fdv_status.snr);
    if (w == L_SIDE) {                  /* VA3BPF / SYNC  SNR 6 dB */
        set(l->caller, text);
        set_colour(l->caller, UI_FG);
        set(l->name, tr(STR_CALL_FDV_SYNC));
        set_colour(l->name, sync ? UI_GREEN : UI_FAINT);
        set(l->dst, sync ? snr : "");
        set_colour(l->dst, UI_FG);
    } else {                            /* SYNC  SNR 6 dB  VA3BPF   FreeDV 700D */
        lv_snprintf(mode, sizeof mode, tr(STR_CALL_FDV_MODE), radio_fdv_name(radio_fdv_mode()));
        set(l->caller, tr(STR_CALL_FDV_SYNC));
        set_colour(l->caller, sync ? UI_GREEN : UI_FAINT);
        set(l->name, sync ? snr : "");
        set_colour(l->name, UI_FG);
        set(l->dst, text);
        set_colour(l->dst, UI_CYAN);
        set(l->mode, mode);
    }
    set(l->time, "");
}
#endif

void call_ui_update(uint32_t hz, int dv, int sig_db)
{
    static struct call c;
    static uint32_t peak_of;            /* the call the peak is of (its start), */
    static int peak = -128;             /* the strongest signal in it */
    struct call ended;
    struct call_entry e;
    struct desc d;
    char t[16];
    int on, w, mode = call_ui_show();
    uint32_t now = now_ms();

    call_rx_get(&c);                    /* 0: it was changing; the last copy stands */
    if (c.active) {
        if (peak_of != c.start_ms) {
            peak_of = c.start_ms;
            peak = -128;
        }
        if (sig_db > peak)
            peak = sig_db;
        call_alert_rx(&c, hz);          /* is it for us? */
    }
    /* every call that ended goes to the history, shown or not */
    while (call_rx_ended(&ended)) {
        if (!ended.have_ids && !ended.text[CALL_T_SRC][0])
            continue;                   /* nothing decoded of it: nothing to keep */
        call_alert_rx(&ended, hz);      /* one that was over before the screen's turn */
        if (!ended.net && !hotspot_takes_rf())
            beep_over();                /* SET > DV Set > Standby Beep (beep.h) */
        call_log_make(&ended, hz, ended.start_ms == peak_of ? peak : -128, &e);
        call_path_keep(&e, shift_on(&e), ended.net || nt_is_on() || hotspot_takes_rf());
        call_log_add(&e);
    }

    now_on = (dv || c.net) && (c.have_ids || c.text[CALL_T_SRC][0]) && (c.active || now - c.last_ms < HOLD_MS);
    now_active = now_on && c.active;
    now_net = c.net || hotspot_takes_rf();
    now_sig = sig_db;
    if (now_on) {
        call_log_make(&c, hz, peak, &e);
        live = e;
        now_len_s = ((c.active ? now : c.last_ms) - c.start_ms) / 1000;
    }
    on = now_on && dv && mode != CALL_SHOW_OFF;
    live_on = on;
    if (on) {
        describe(&e, &d);
        duration(t, sizeof t, now_len_s);
        if (mode == CALL_SHOW_CARD && card.box)
            update_card(&e, &d, t, c.active);
    }
    w = show_line(on && mode == CALL_SHOW_LINE);
    if (w >= 0)
        update_line(&lines[w], &e, &d, t);
    show(card.box, on && mode == CALL_SHOW_CARD);

    if (pg.want != W_STAY) {            /* a page asked for by a touch or key */
        if (!pg.root && ui_popup_is_open())
            ui_popup_close();           /* opened from the FUNC popup */
        if (pg.want == W_CLOSE)
            page_close();
        else if (pg.want == W_DASH)
            dash_build();
        else
            page_build(pg.want == W_DETAIL);
        pg.want = W_STAY;
    }
    if (pg.root) {                      /* a history page: as the list is now */
        if (pg.dash)
            dash_update();
        else if (pg.detail)
            detail_update();
        else
            list_update();
    }
}

/* ------------------------------------------------------------ the station page */

const char *call_ui_mode_name(int mode)
{
    return mode_name(mode);
}

int call_ui_web(int i, struct call_web *o)
{
    struct needed_extra nx;
    struct call_entry e;
    struct settings s;
    struct call c;
    struct desc d;
    char us[3];
    int n;

    lv_memzero(o, sizeof *o);
    if (i < 0) {
        if (!now_on || !call_rx_get(&c) || !c.active)
            return 0;
        e = live;
        o->on = 1;
        o->net = c.net;
        o->len_s = (int)((now_ms() - c.start_ms) / 1000);
    } else {
        if (!call_log_get(i, &e))
            return 0;
        o->len_s = e.len_s;
        settings_get(&s);
        o->age_s = e.start == s.starts ? (int)(now_ms() / 1000 - e.at_s) : -1;
    }
    describe(&e, &d);
    lv_snprintf(o->from, sizeof o->from, "%s", d.caller);
    lv_snprintf(o->name, sizeof o->name, "%s", d.name);
    lv_snprintf(o->to, sizeof o->to, "%s", d.dst);
    lv_snprintf(o->place, sizeof o->place, "%s", d.place);
    lv_snprintf(o->extra, sizeof o->extra, "%s", d.extra);
    o->mode = mode_name(e.mode);
    o->hz = e.hz;
    if (d.caller[0]) {
        lv_memzero(&nx, sizeof nx);
        needed_who(&nx, d.caller, us);
        needed_mark(d.caller, qso_needed_band(e.hz), needed_dv_mode(e.mode), NULL,
                    qso_needed_path(qso_path_prop(call_path_of(&e, shift_on(&e)))), &nx, o->need, sizeof o->need);
        n = (int)lv_strlen(o->need);
        if (n && o->need[n - 1] == ' ')
            o->need[n - 1] = 0;
    }
    return 1;
}

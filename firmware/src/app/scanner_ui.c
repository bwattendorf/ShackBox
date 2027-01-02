/* SCAN > SCANNER and the scanner while it runs: see scanner_ui.h.
 * Receive only: it tunes and listens; nothing here keys or transmits. */
#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"
#include "call_rx.h"
#include "dmr.h"
#include "dstar.h"
#include "dv_look.h"
#include "entry.h"
#include "gps.h"
#include "heap_room.h"
#include "lang.h"
#include "lib.h"
#include "memory.h"
#include "menu_ui.h"
#include "nxdn.h"
#include "p25.h"
#include "popup.h"
#include "radio.h"
#include "radio_region.h"
#include "recfile.h"
#include "scanner.h"
#include "scanner_file.h"
#include "scanner_found.h"
#include "scanner_sets.h"
#include "scanner_ui.h"
#include "scan_ui.h"
#include "sd_paths.h"
#include "settings.h"
#include "theme.h"
#include "ysf.h"

#define SAVE_MS 2000                    /* what is on, to the card this long after the last change */
#define NOTE_SHOW_MS 3000               /* "ENCRYPTED" or "OTHER CODE" shown that long after a skip */
#define P25_UNITS_CODE 2                /* P25 data units in a reception before its NAC is taken as its own */

static struct {
    struct scanner_mem *m;              /* the block: 0 none */
    int started;                        /* the scan began on it */
    struct scanner_heard rx;            /* the reception now, for the log */
    int in_rx;                          /* rx is one */
    uint32_t rx_ms;                     /* when it began */
    uint32_t note_until;                /* the status says note's skip until then */
    uint8_t note;                       /* 0 encrypted, 1 another code */
    lv_obj_t *chip, *chip_text;
    int chip_rx;                        /* what the chip shows: -1 nothing yet */
    const struct scanner_ch *chip_ch;
    int det_mode;                       /* AUTO: the radio's mode the count below is of; -1 none */
    uint32_t det_sync0;                 /* ... its decoder's found count when it came to it (scanner_found.h) */
    struct dv_look dv;                  /* the channel, in a digital voice mode */
    struct scanner_src src;             /* SOURCE: what it scans */
    uint32_t was_hz;                    /* where the radio was before the scan, for ADD */
    int was_mode;
    struct scanner_ch add;              /* ADD: the channel its key shows; hz 0 none */
    char add_group[SCNR_GNAME + 1];
    int count;                          /* the channels of a pass now */
    int dirty;                          /* lists is newer than the card's STATE.TXT */
    uint32_t save_ms;                   /* ... and is written then, if save */
    int save;
    uint8_t op;                         /* what the card was asked for last: OP_* */
    char op_list[SCNR_LIST_NAME + 1], op_to[SCNR_LIST_NAME + 1];
} s = { .chip_rx = -1, .det_mode = -1 };

enum { OP_ADD, OP_NEW, OP_RENAME, OP_DELETE };

/* the lists there are and which are on, with the sets (scanner.h): the
 * screen's task's, from the card with each start (scanner_file_open) */
static struct scanner_keep lists;

#define CELLS 9                         /* SOURCE's keys: three rows of three */
enum panel_mode { P_LISTS, P_SETS, P_EDIT, P_ONE, P_ADD };

static struct {
    lv_obj_t *root, *status, *source, *name, *detail, *ids, *heard_head;
    lv_obj_t *group[SCNR_GROUPS], *group_text[SCNR_GROUPS];
    lv_obj_t *heard[SCNR_RECENT];
    lv_obj_t *run_text, *hold_key, *unlock_text;
    int8_t look[SCNR_GROUPS + 1];        /* the tiles' looks now (the last: HOLD); -1 not set */
    uint32_t colour[SCNR_GROUPS + 1];   /* the groups' and the status' text colours now */
    void (*exit)(void);
    int no_channels;                    /* nothing to scan was found */
    lv_obj_t *source_text, *all_on, *all_on_text;
    int top;
    lv_obj_t *panel;                    /* SOURCE's keys, over the page; 0 shut */
    enum panel_mode mode;               /* ... and which of them */
    lv_obj_t *cell[CELLS], *cell_t[CELLS], *info[2];
    int8_t cell_of[CELLS];              /* a list's number, or SCNR_SRC_* + 16; -1 none, -2 NEW */
    int8_t cell_look[CELLS];
    char edit[SCNR_LIST_NAME + 1];      /* P_ONE: the list */
    int sure;                           /* ... DELETE touched once */
    int lists_n;                        /* the lists there were as the keys were made */
    char names[SCNR_LISTS][SCNR_LIST_NAME + 1];
    int part, sub;                      /* the groups' tiles: this part's, the first seven or the eighth */
    int again;                          /* start as soon as the block before is given back */
} v;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* ------------------------------------------------------------ the log */

/* @mode's decoder's counters: data units or frames synced, voice frames
 * (P25: whole data units, each with its NAC, and LDUs; YSF: FICHs
 * decoded) */
static void counters(int mode, uint32_t *syncs, uint32_t *voice)
{
    *syncs = *voice = 0;
    if (mode == RADIO_P25) {
        *syncs = p25_stats.units;
        *voice = p25_stats.ldus;
    } else if (mode == RADIO_DMR) {
        *syncs = dmr_stats.syncs;
        *voice = dmr_stats.voice;
    } else if (mode == RADIO_NXDN48 || mode == RADIO_NXDN96) {
        *syncs = nxdn_stats.frames;
        *voice = nxdn_stats.voice;
    } else if (mode == RADIO_YSF) {
        *syncs = ysf_stats.fichs;
        *voice = ysf_stats.voice;
    } else if (mode == RADIO_DV) {
        *syncs = dstar_stats.syncs;
        *voice = dstar_stats.voice;
    }
}

static void heard_begin(uint32_t now)
{
    const struct scanner_ch *c = scanner_cur(&s.m->sc);

    if (!c)
        return;
    memset(&s.rx, 0, sizeof s.rx);
    s.rx.hz = c->hz;
    s.rx.mode = (int8_t)scanner_ch_mode(c);
    memcpy(s.rx.name, c->name, sizeof s.rx.name);
    memcpy(s.rx.group, s.m->list.group[c->group], sizeof s.rx.group);
    if (gps.time_ok && gps.year >= 2020 && gps.year < 2100) {
        s.rx.date = rec_fat_date(gps.year, gps.month, gps.day);
        s.rx.sod = (uint32_t)(gps.hh * 3600 + gps.mm * 60 + gps.ss);
    }
    s.rx.up_s = now / 1000;
    counters(s.rx.mode, &s.m->sync0, &s.m->voice0);
    s.det_mode = -1;                    /* an AUTO channel's count begins anew */
    s.in_rx = 1;
    s.rx_ms = now;
}

static void heard_end(uint32_t len_ms)
{
    char t[SCNR_LOG_LINE];
    struct scanner_mem *m = s.m;

    if (!s.in_rx)
        return;
    s.in_rx = 0;
    s.rx.len_s = len_ms / 1000;
    scanner_file_line(m, t, scanner_log_line(t, &s.rx, memory_mode_name(s.rx.mode)));
    memmove(&m->recent[1], &m->recent[0], sizeof m->recent[0] * (SCNR_RECENT - 1));
    m->recent[0] = s.rx;
    if (m->n_recent < SCNR_RECENT)
        m->n_recent++;
}

static void note(uint32_t now, int which)
{
    s.note = (uint8_t)which;
    s.note_until = now + NOTE_SHOW_MS;
}

/* a digital channel being received: what it is (voice, data, no sync),
 * the code heard (a call's, or P25's NAC from its data units), the
 * decoder's IDs, and encryption. A code not the channel's: not ours, not
 * logged, and on (scanner_heard_code). */
static void heard_call(uint32_t now)
{
    struct scanner_mem *m = s.m;
    struct call c;
    uint32_t syncs, voice;
    uint16_t code = 0;
    int got;

    if (!s.in_rx || !RADIO_MODE_DV(s.rx.mode) || m->sc.state != SCNR_RECEIVING)
        return;
    counters(s.rx.mode, &syncs, &voice);
    syncs -= m->sync0;
    voice -= m->voice0;
    s.rx.kind = (uint8_t)scanner_kind(s.rx.mode, syncs, voice, now - s.rx_ms);
    if (s.rx.mode == RADIO_P25 && syncs >= P25_UNITS_CODE)
        code = (uint16_t)(SCNR_CODE_ON | (p25_stats.last_nac & 0xFFFu));
    /* a call of this reception (not one changing, or from before) */
    got = call_rx_get(&c) && c.active && (int32_t)(c.last_ms - s.rx_ms) >= 0;
    if (got) {
        s.rx.kind = SCNR_K_VOICE;
        if (c.have_ids) {
            s.rx.ids = 1;
            s.rx.src = c.src;
            s.rx.dst = c.dst;
            s.rx.to_group = (c.flags & CALL_GROUP) != 0;
            if (scanner_code_heard(s.rx.mode, c.x1, c.x2))
                code = scanner_code_heard(s.rx.mode, c.x1, c.x2);
        }
    }
    if (code)
        s.rx.code = code;
    if (code && scanner_heard_code(&m->sc, now, code)) {
        s.in_rx = 0;                    /* another user of the frequency: not logged */
        if (!m->sc.hold)
            note(now, 1);               /* and left (held: stays, quietly) */
        return;
    }
    if (got && (c.flags & CALL_CRYPT)) {        /* never decoded: said, and on */
        s.rx.crypt = 1;
        note(now, 0);
        scanner_skip(&m->sc, now, scanner_cfg_now(&m->sc)->skip_ms);
    }
}

/* an AUTO channel being received: the decoders tried in turn until one
 * syncs, then its IDs as any (scanner_detect); none: FM. 1 and *@hz,
 * *@mode: the mode to listen in now, tuned as the scan's own tunes are
 * (receive only); else 0. */
static int detect(uint32_t now, uint32_t *hz, int *mode)
{
    struct scanner_mem *m = s.m;
    const struct scanner_ch *c = scanner_cur(&m->sc);
    int mode_now = radio.mode;

    if (!c || !(c->flags & SCNR_AUTO) || !s.in_rx)
        return 0;
    if (mode_now != s.det_mode) {       /* the radio came to a mode: its count from here */
        s.det_mode = mode_now;
        s.det_sync0 = scanner_found_count(mode_now);
    }
    if (!scanner_detect(&m->sc, now, mode_now, scanner_found(mode_now, s.det_sync0), mode))
        return 0;
    *hz = c->hz;
    s.det_mode = -1;
    s.rx.mode = (int8_t)*mode;          /* the reception's (and the log's) mode now */
    s.rx.kind = *mode == RADIO_FM ? SCNR_K_NOSYNC : SCNR_K_NONE;
    counters(*mode, &m->sync0, &m->voice0);
    s.rx_ms = now;                      /* its kind and calls from here */
    return 1;
}

/* ------------------------------------------------------------ the chip */

static void chip_click(lv_event_t *e)
{
    (void)e;
    scanner_ui_stop();
}

static void chip_show(int on)
{
    if (on && !s.chip) {
        s.chip = ui_box(lv_layer_top(), (LV_HOR_RES - 160) / 2, 1, 160, 21);
        lv_obj_set_style_bg_opa(s.chip, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(s.chip, 4, 0);
        lv_obj_add_flag(s.chip, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_ext_click_area(s.chip, 8);
        lv_obj_add_event_cb(s.chip, chip_click, LV_EVENT_CLICKED, 0);
        s.chip_text = ui_text(s.chip, &ui_font_bold_16, UI_BG0, "");
        lv_obj_center(s.chip_text);
        s.chip_rx = -1;
    } else if (!on && s.chip) {
        lv_obj_delete(s.chip);
        s.chip = 0;
    }
}

static void chip_update(void)
{
    const struct scanner_ch *c = scanner_cur(&s.m->sc);
    int rx = s.m->sc.state == SCNR_RECEIVING && c;

    chip_show(!v.root);                 /* not over the page's own title */
    if (!s.chip)
        return;
    if (rx == s.chip_rx && (!rx || c == s.chip_ch))
        return;
    s.chip_rx = rx;
    s.chip_ch = c;
    lv_label_set_text(s.chip_text, rx ? c->name : tr(STR_SCANNER_SCANNER));
    lv_obj_set_style_bg_color(s.chip, ui_c(rx ? UI_GREEN : UI_AMBER), 0);
}

/* ------------------------------------------------------------ the scanner */

int scanner_ui_running(void)
{
    return s.m != 0;
}

int scanner_ui_hopping(void)
{
    return s.m && s.started && !s.m->sc.hold && s.m->sc.state != SCNR_RECEIVING && s.m->sc.state != SCNR_EMPTY;
}

void scanner_ui_stop(void)
{
    if (!s.m)
        return;
    if (s.started && s.in_rx)
        heard_end(s.m->sc.last_open - s.m->sc.rx_start);
    scanner_stop(&s.m->sc);
    scanner_file_close(s.m);
    s.m = 0;
    s.started = 0;
    s.in_rx = 0;
    chip_show(0);
}

/* whose band plans the sets are from: the radio's region; not known, the
 * grid of SET > My Station says which side of the Atlantic (none: this one) */
static int plan(void)
{
    struct settings set;

    switch (radio_region_rx()) {
    case RADIO_RX_AMERICAS: return SCNR_PLAN_AMERICAS;
    case RADIO_RX_EUROPE: return SCNR_PLAN_EUROPE;
    case RADIO_RX_JAPAN: return SCNR_PLAN_JAPAN;
    default: break;
    }
    settings_get(&set);
    return (set.ft8_grid[0] & 0xDF) >= 'I' && (set.ft8_grid[0] & 0xDF) <= 'R' ? SCNR_PLAN_EUROPE : SCNR_PLAN_AMERICAS;
}

/* lists changed: on the card a little later */
static void changed(void)
{
    s.dirty = s.save = 1;
    s.save_ms = now_ms() + SAVE_MS;
}

/* ... now, once the time has come (any page, the scan stopped or not) */
static void save_poll(uint32_t now)
{
    int a = scanner_file_kept();

    if (a == SCNR_A_DONE && !s.save)
        s.dirty = 0;                    /* (failed: still newer, and written with the next change or start) */
    if (s.save && (int32_t)(now - s.save_ms) >= 0 && !scanner_file_keep(&lists))
        s.save = 0;
}

/* SOURCE as last chosen: the lists and sets that are on (SCNR_SRC_FILE),
 * or the memories or a band alone. A set alone, chosen before there were
 * several (#293): that one on. */
static void source_load(void)
{
    struct settings set;
    struct scanner_saved sv;

    settings_get(&set);
    scanner_saved_load(&sv, &set);
    s.src = sv.src;
    if (!lists.n)
        scanner_keep_first(&lists, &sv);        /* until the card's is read */
    if (s.src.kind >= SCNR_SRC_SET) {
        if (scanner_set_name(s.src.kind - SCNR_SRC_SET, plan())) {
            for (int i = 0; i < lists.n; i++)
                lists.l[i].on = 0;
            lists.sets = (uint16_t)(1u << (s.src.kind - SCNR_SRC_SET));
            changed();
        }
        s.src.kind = SCNR_SRC_FILE;
    } else if (s.src.kind == SCNR_SRC_BAND && !s.src.lo) {
        s.src.kind = SCNR_SRC_FILE;
    }
    if (s.dirty && !s.save)
        changed();                      /* not written the last time: again */
}

/* set @i is on, and this region has it */
static int set_on(int i)
{
    return (lists.sets >> i & 1) && scanner_set_name(i, plan());
}

/* line @i of STR_SCANNER_LISTS (one text: ShackBox's own table is full) */
enum { T_LISTS, T_SETS, T_PASS, T_NONE, T_TOUCH, T_WHICH, T_NAME, T_FULL, T_LEAVES, T_FIRST, T_LEFT };

static const char *words(int i, char *out, int size)
{
    const char *t = tr(STR_SCANNER_LISTS), *e;
    int n = 0;

    while (i-- > 0 && (t = strchr(t, '\n')))
        t++;
    if (t) {
        e = strchr(t, '\n');
        n = e ? (int)(e - t) : (int)strlen(t);
        if (n > size - 1)
            n = size - 1;
        memcpy(out, t, (unsigned)n);
    }
    out[n] = 0;
    return out;
}

static const char *source_name(int kind)
{
    const char *n = kind >= SCNR_SRC_SET ? scanner_set_name(kind - SCNR_SRC_SET, plan()) : 0;

    return n ? n : kind == SCNR_SRC_MEM ? tr(STR_MENU_MEMORY) : kind == SCNR_SRC_BAND ? tr(STR_RPTDIR_BAND) : "";
}

/* what is scanned, short: "FIRE", "FIRE +2"; the memories, a band */
static void source_short(char *t, int size)
{
    const char *one = 0;
    int n = 0;

    if (s.src.kind != SCNR_SRC_FILE) {
        lv_snprintf(t, size, "%s", source_name(s.src.kind));
        return;
    }
    for (int i = 0; i < lists.n; i++)
        if (lists.l[i].on && !n++)
            one = lists.l[i].name;
    for (int i = 0; i < SCNR_SET_N; i++)
        if (set_on(i) && !n++)
            one = scanner_set_name(i, plan());
    if (n > 1)
        lv_snprintf(t, size, "%s +%d", one, n - 1);
    else
        lv_snprintf(t, size, "%s", n ? one : tr(STR_SCAN_OFF));
}

static void begin(void)
{
    int wait;

    v.no_channels = 0;
    if (s.m)
        return;
    source_load();
    s.m = scanner_file_open(&wait, &lists, s.dirty, s.src.kind == SCNR_SRC_FILE);
    s.started = 0;
    s.in_rx = 0;
    if (!s.m)
        menu_ui_note(wait ? tr(STR_SCANNER_WAIT) : HEAP_NO_ROOM);
}

/* the lists' groups and lockouts now into lists, to be written */
static void keep_lists(void)
{
    const struct scanner_list *l = s.m && s.started ? &s.m->list : 0;

    for (int i = 0; l && i < l->n_from; i++)
        if (l->from[i].id < lists.n) {          /* (a set's last until the scanner stops) */
            scanner_from_get(&s.m->sc, &l->from[i], &lists.l[l->from[i].id]);
            changed();
        }
    if (l)
        s.count = scanner_count(&s.m->sc);
}

/* SOURCE, and the memories' groups turned off and lockouts now, into the
 * settings (on the card SETTINGS_SAVE_DELAY_MS later), for the next start */
static void keep(void)
{
    struct settings set;
    struct scanner_saved sv;

    settings_get(&set);
    scanner_saved_load(&sv, &set);
    /* a band's last until the scanner stops; the lists' are in STATE.TXT */
    if (s.m && s.started && !s.m->list.n_from && s.src.kind <= SCNR_SRC_MEM)
        scanner_saved_get(&s.m->sc, &sv);
    sv.src = s.src;
    settings_get(&set);
    scanner_saved_store(&set, &sv);
    settings_set(&set);                 /* not changed: nothing to save */
}

/* the last start's groups and lockouts on @sc, if they are of its list */
static void restore(struct scanner *sc)
{
    struct settings set;
    struct scanner_saved sv;

    settings_get(&set);
    scanner_saved_load(&sv, &set);
    scanner_saved_apply(sc, &sv);
}

/* the lists read: the scan begins (on the memories when a list is on and
 * there is no file, as it was with one list) */
static void loaded(uint32_t now)
{
    struct scanner_mem *m = s.m;

    lists = m->keep;                    /* those that are there */
    if (s.src.kind == SCNR_SRC_FILE)
        scanner_sets_add(&m->list, lists.sets, plan(), radio_can_tune);
    if (s.src.kind == SCNR_SRC_BAND) {
        scanner_band_list(&m->list, &s.src);
    } else if (s.src.kind == SCNR_SRC_MEM || (!m->list.n_from && scanner_keep_on(&lists))) {
        scanner_list_from_mem(&m->list, memory_get, MEM_N);
        scanner_group_by_band(&m->list);
    }
    if (!m->list.n) {
        v.no_channels = 1;
        scanner_ui_stop();
        return;
    }
    scanner_list_twins(&m->list);
    scanner_init(&m->sc, &m->list, &m->list.cfg);   /* the defaults; a list's SET lines are its part's */
    for (int i = 0; i < m->list.n_from; i++)
        if (m->list.from[i].id < lists.n)
            scanner_from_apply(&m->sc, &m->list.from[i], &lists.l[m->list.from[i].id]);
    if (!m->list.n_from && s.src.kind <= SCNR_SRC_MEM)
        restore(&m->sc);
    memset(&s.dv, 0, sizeof s.dv);
    scanner_start(&m->sc, now);
    s.started = 1;
    s.count = scanner_count(&m->sc);
}

void scanner_ui_poll(void)
{
    uint32_t now = now_ms(), hz = 0;
    int mode = -1, ev;

    save_poll(now);
    if (!s.m)
        return;
    if (!s.started) {
        if (scanner_file_state() != SCNR_F_LOADED)
            return;
        loaded(now);
        if (!s.m)
            return;
    }
    scan_ui_look(&s.m->sc.look, now);
    ev = scanner_poll(&s.m->sc, now, radio.rx ? radio.hz : 0,
                      scan_ui_open(&s.dv, now, s.m->sc.state != SCNR_RECEIVING), &hz, &mode);
    if (ev & SCNR_EV_ENDED)
        heard_end(s.m->sc.ended_ms);
    if (ev & SCNR_EV_HEARD)
        heard_begin(now);
    if (!(ev & SCNR_EV_TUNE) && detect(now, &hz, &mode))
        ev |= SCNR_EV_TUNE;             /* an AUTO channel's next mode, the same way */
    if (ev & SCNR_EV_TUNE)
        radio_request(hz, mode);
    heard_call(now);
    chip_update();
}

/* ------------------------------------------------------------ the page */

static void on_run(lv_event_t *e)
{
    (void)e;
    if (s.m)
        scanner_ui_stop();
    else
        begin();
}

static void on_hold(lv_event_t *e)
{
    (void)e;
    if (s.m && s.started)
        scanner_hold(&s.m->sc, !s.m->sc.hold);
}

static void on_skip(lv_event_t *e)
{
    (void)e;
    if (s.m && s.started)
        scanner_skip(&s.m->sc, now_ms(), SCNR_SKIP_MS);
}

static void on_lockout(lv_event_t *e)
{
    (void)e;
    if (s.m && s.started) {
        scanner_lockout(&s.m->sc, now_ms());
        keep_lists();
        keep();
    }
}

static void on_unlock(lv_event_t *e)
{
    (void)e;
    if (s.m && s.started) {
        scanner_unlock_all(&s.m->sc);
        keep_lists();
        keep();
    }
}

/* The groups' tiles: one list's or set's at a time. Several on: the last
 * tile has the name of the one whose groups these are, and goes on to the
 * next one's (a list of eight groups: its eighth first). */
#define TILE_NEXT (SCNR_GROUPS - 1)

static int several(void)
{
    return s.m && s.started && s.m->list.n_from > 1;
}

static const struct scanner_from *part_shown(void)
{
    if (v.part >= s.m->list.n_from)     /* begun anew with fewer */
        v.part = v.sub = 0;
    return &s.m->list.from[v.part];
}

/* tile @i's group, or -1 */
static int tile_group(int i)
{
    const struct scanner_from *f;

    if (!s.m || !s.started)
        return -1;
    if (!several())
        return i < s.m->list.n_groups ? i : -1;
    f = part_shown();
    i += v.sub * TILE_NEXT;
    return i < f->n_g && i - v.sub * TILE_NEXT < TILE_NEXT ? f->g0 + i : -1;
}

static void on_group(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e), g = tile_group(i);

    if (several() && i == TILE_NEXT) {
        if (part_shown()->n_g > TILE_NEXT && !v.sub) {
            v.sub = 1;
        } else {
            v.sub = 0;
            v.part = (v.part + 1) % s.m->list.n_from;
        }
        return;
    }
    if (g >= 0) {
        scanner_group_set(&s.m->sc, g, !s.m->sc.on[g], now_ms());
        keep_lists();
        keep();
    }
}

static void on_all_on(lv_event_t *e)
{
    (void)e;
    if (s.m && s.started) {
        scanner_groups_on(&s.m->sc);
        keep_lists();
        keep();
    }
}

/* ------------------------------------------------------------ SOURCE */

static void panel_build(enum panel_mode mode);
static void panel_show(enum panel_mode mode);

static void panel_shut(void)
{
    if (v.panel)
        lv_obj_delete_async(v.panel);   /* from one of its own keys */
    v.panel = 0;
}

/* what is scanned has changed: the scan that runs stopped, and begun anew */
static void source_apply(void)
{
    keep();
    scanner_ui_stop();
    v.again = 1;
}

/* @src alone scanned from now on */
static void source_set(const struct scanner_src *src)
{
    s.src = *src;
    source_apply();
    panel_shut();
}

static void band_typed(const char *t)
{
    struct scanner_src src = s.src;

    if (!v.root)
        return;                         /* the page closed under it */
    if (scanner_band_parse(t, &src)) {
        menu_ui_note(tr(STR_SCAN_SCAN_NO_RANGE_HERE));
        return;
    }
    src.kind = SCNR_SRC_BAND;
    src.mode = (int8_t)scanner_band_mode(src.lo, s.was_mode);
    source_set(&src);
}

static void band_ask(void)
{
    char t[UI_ENTRY_MAX + 16];

    scanner_band_text(t, sizeof t, &s.src);
    ui_entry_open(tr(STR_SCANNER_BAND_ENTER), UI_ENTRY_LINE, t, 32, band_typed);
    ui_entry_web_enter_ok();            /* receive only: where to listen */
}

/* the channel ADD offers: the one being received or held, when it is not
 * from a list already; else where the radio was before the scan */
static void add_pick(void)
{
    const struct scanner_ch *c = s.m && s.started && (s.m->sc.state == SCNR_RECEIVING || s.m->sc.hold)
                                     ? scanner_cur(&s.m->sc) : 0;
    const struct scanner_from *f = c ? scanner_from_group(&s.m->list, c->group) : 0;

    if (f ? f->id < SCNR_LISTS : s.src.kind == SCNR_SRC_FILE)
        c = 0;
    memset(&s.add, 0, sizeof s.add);
    lv_snprintf(s.add_group, sizeof s.add_group, "ADDED");
    if (c) {
        s.add = *c;
        s.add.mode = (int8_t)scanner_ch_mode(c);
        lv_snprintf(s.add_group, sizeof s.add_group, "%s", s.m->list.group[c->group]);
    } else if (s.was_hz && scanner_mode_ok(s.was_mode) && scanner_rx_range(s.was_hz)) {
        s.add.hz = s.was_hz;
        s.add.mode = (int8_t)s.was_mode;
        lv_snprintf(s.add.name, sizeof s.add.name, "%u.%04u", (unsigned)(s.was_hz / 1000000u),
                    (unsigned)(s.was_hz % 1000000u / 100u));
    }
}

/* "146.5200 FM", what ADD adds */
static void add_what(char *t, int size)
{
    lv_snprintf(t, size, "%u.%04u %s", (unsigned)(s.add.hz / 1000000u), (unsigned)(s.add.hz % 1000000u / 100u),
                memory_mode_name(s.add.mode));
}

/* the card asked for @op on a list (@r as it answered): its answer comes to
 * add_poll */
static void asked(int op, const char *list, const char *to, int r)
{
    if (r) {
        menu_ui_note(HEAP_NO_ROOM);
        return;
    }
    s.op = (uint8_t)op;
    lv_snprintf(s.op_list, sizeof s.op_list, "%s", list);
    lv_snprintf(s.op_to, sizeof s.op_to, "%s", to);
}

static void add_named(const char *name)
{
    if (s.add.hz)
        asked(OP_ADD, s.op_list, "",
              scanner_file_add(s.op_list, s.add.hz, s.add.mode, name[0] ? name : s.add.name, s.add_group));
}

/* ADD into list @i: under what name? */
static void add_to(int i)
{
    char t[40];

    panel_shut();
    lv_snprintf(s.op_list, sizeof s.op_list, "%s", lists.l[i].name);
    lv_snprintf(t, sizeof t, "%s: %s", s.op_list, tr(STR_PRESET_F_NAME));
    ui_entry_open(t, UI_ENTRY_CALL, s.add.name, SCNR_NAME, add_named);
    ui_entry_web_enter_ok();            /* a name in a list */
}

/* the lists ADD may go to: those that are on, or all when none is */
static int add_may(int i)
{
    return i < lists.n && (lists.l[i].on || s.src.kind != SCNR_SRC_FILE || !scanner_keep_on(&lists));
}

static void on_add(lv_event_t *e)
{
    int n = 0, one = 0;

    (void)e;
    if (!s.add.hz) {
        panel_shut();
        menu_ui_note(tr(STR_FILTER_NOT_HERE));
        return;
    }
    for (int i = 0; i < lists.n; i++)
        if (add_may(i) && !n++)
            one = i;
    if (n == 1)
        add_to(one);
    else
        panel_show(P_ADD);
}

/* a list's name typed: as the card has it, or 0 and a note why not */
static int name_typed(const char *t, char *name)
{
    char w[64], n[80];

    lv_snprintf(name, SCNR_LIST_NAME + 1, "%s", t);
    if (!scanner_list_name_ok(t))
        menu_ui_note(words(T_NAME, w, sizeof w));
    else if (scanner_keep_find(&lists, name) >= 0) {
        lv_snprintf(n, sizeof n, "%s: %s", name, tr(STR_PRESET_E_DUPLICATE));
        menu_ui_note(n);
    } else {
        return 1;
    }
    return 0;
}

static void new_typed(const char *t)
{
    char name[SCNR_LIST_NAME + 1];

    if (v.root && name_typed(t, name))
        asked(OP_NEW, name, "", scanner_file_new(name));
}

static void rename_typed(const char *t)
{
    char name[SCNR_LIST_NAME + 1];

    if (v.root && v.edit[0] && strcmp(t, v.edit) && name_typed(t, name))
        asked(OP_RENAME, v.edit, name, scanner_file_rename(v.edit, name));
}

/* a list made, renamed or deleted on the card: lists says so too */
static void op_done(void)
{
    struct scanner_lkeep was;
    int i = scanner_keep_find(&lists, s.op_list);

    if (s.op == OP_NEW) {
        if (i < 0)
            i = scanner_keep_add(&lists, s.op_list);
        if (i > 0)
            lists.l[i].on = 1;
        s.src.kind = SCNR_SRC_FILE;
    } else if (i > 0) {
        was = lists.l[i];
        scanner_keep_drop(&lists, i);
        if (s.op == OP_RENAME && (i = scanner_keep_add(&lists, s.op_to)) > 0) {
            lv_snprintf(was.name, sizeof was.name, "%s", s.op_to);
            lists.l[i] = was;
        }
    }
    /* (the scan's own numbers of the lists are the old ones: stopped before
     * they are used again) */
    scanner_ui_stop();
    changed();
    source_apply();
    if (v.panel)
        panel_build(P_LISTS);           /* in scanner_ui_update(), which goes on to fill it */
}

/* the card's answer, said once */
static void add_poll(void)
{
    char t[80], w[64];
    int a = scanner_file_added(), i;

    if (a == SCNR_A_DONE) {
        if (s.op == OP_DELETE)
            lv_snprintf(t, sizeof t, tr(STR_PRESET_DELETED), s.op_list);
        else
            lv_snprintf(t, sizeof t, tr(STR_THEME_SAVED), s.op == OP_RENAME ? s.op_to : s.op_list);
        if (s.op != OP_ADD)
            op_done();
        else if (s.m && s.src.kind == SCNR_SRC_FILE && (i = scanner_keep_find(&lists, s.op_list)) >= 0 && lists.l[i].on) {
            scanner_ui_stop();          /* the list scanned: with the new channel */
            v.again = 1;
        }
    } else if (a == SCNR_A_THERE && s.op != OP_ADD) {
        lv_snprintf(t, sizeof t, "%s: %s", s.op == OP_RENAME ? s.op_to : s.op_list, tr(STR_PRESET_E_DUPLICATE));
    } else if (a == SCNR_A_THERE) {
        add_what(w, sizeof w);
        lv_snprintf(t, sizeof t, tr(STR_SCANNER_IN_LIST), w);
    } else if (a == SCNR_A_FULL) {
        lv_snprintf(t, sizeof t, "%s", tr(STR_PRESET_SAVE_FULL));
    } else if (a == SCNR_A_FAILED) {
        lv_snprintf(t, sizeof t, "%s", tr(STR_HSP_NOT_SAVED));
    } else {
        return;
    }
    menu_ui_note(t);
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (v.exit)
        v.exit();
}

static lv_obj_t *key_on(lv_obj_t *on, int x, int y, int w, int h, lv_event_cb_t cb, void *arg)
{
    lv_obj_t *k = ui_box(on, x, y, w, h);

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, arg);
    return k;
}

static lv_obj_t *key(int x, int y, int w, int h, lv_event_cb_t cb, void *arg)
{
    return key_on(v.root, x, y, w, h, cb, arg);
}

static lv_obj_t *key_text(lv_obj_t *k, const char *t)
{
    lv_obj_t *l = ui_text(k, &ui_font_bold_16, UI_FG, t);

    lv_obj_center(l);
    return l;
}

#define CELL_NEW (-2)
#define CELL_SRC 16                     /* + SCNR_SRC_*: MEMORY, BAND, a set */

/* key @i is a list's and that list is not where it was: another card, or
 * one list more or less since the keys were made */
static int cell_old(int i)
{
    int c = v.cell_of[i];

    return v.cell[i] && c >= 0 && c < CELL_SRC &&
           (c >= lists.n || strcmp(v.names[c], lists.l[c].name));
}

/* one of SOURCE's nine keys: a list, a set, MEMORY, BAND, NEW */
static void on_cell(lv_event_t *e)
{
    int c = v.cell_of[(int)(intptr_t)lv_event_get_user_data(e)], kind = c - CELL_SRC;
    struct scanner_src src = s.src;
    char w[64];

    if (cell_old((int)(intptr_t)lv_event_get_user_data(e))) {
        ;                               /* never another list than the one it says: made anew (update_panel) */
    } else if (c == CELL_NEW) {
        if (lists.n >= SCNR_LISTS) {
            menu_ui_note(words(T_FULL, w, sizeof w));
        } else {
            ui_entry_open(words(T_NAME, w, sizeof w), UI_ENTRY_CALL, "", SCNR_LIST_NAME, new_typed);
            ui_entry_web_enter_ok();    /* a file's name */
        }
    } else if (v.mode == P_ADD) {
        if (add_may(c))
            add_to(c);
    } else if (v.mode == P_EDIT) {
        if (c > 0 && c < lists.n) {
            lv_snprintf(v.edit, sizeof v.edit, "%s", lists.l[c].name);
            panel_show(P_ONE);
        } else if (!c) {
            menu_ui_note(words(T_FIRST, w, sizeof w));
        }
    } else if (c < CELL_SRC ? c < lists.n : kind >= SCNR_SRC_SET) {
        /* ON or OFF; from the memories or a band: the lists and sets as they were, and this one */
        if (c < CELL_SRC)
            lists.l[c].on = s.src.kind != SCNR_SRC_FILE || !lists.l[c].on;
        else if (s.src.kind != SCNR_SRC_FILE)
            lists.sets |= (uint16_t)(1u << (kind - SCNR_SRC_SET));
        else
            lists.sets ^= (uint16_t)(1u << (kind - SCNR_SRC_SET));
        s.src.kind = SCNR_SRC_FILE;
        changed();
        source_apply();
        scanner_ui_update();
    } else if (kind == SCNR_SRC_BAND) {
        band_ask();
    } else if (kind == SCNR_SRC_MEM) {  /* alone; again: the lists and sets as they were */
        src.kind = s.src.kind == SCNR_SRC_MEM ? SCNR_SRC_FILE : SCNR_SRC_MEM;
        source_set(&src);
    }
}

static void on_panel_return(lv_event_t *e)
{
    (void)e;
    if (v.mode == P_ONE)
        panel_show(P_EDIT);
    else if (v.mode == P_EDIT || v.mode == P_ADD)
        panel_show(P_LISTS);
    else
        panel_shut();
}

static void on_other(lv_event_t *e)
{
    (void)e;
    panel_show(v.mode == P_LISTS ? P_SETS : P_LISTS);
}

static void on_edit(lv_event_t *e)
{
    (void)e;
    panel_show(P_EDIT);
}

static void on_rename(lv_event_t *e)
{
    char w[64];

    (void)e;
    ui_entry_open(words(T_NAME, w, sizeof w), UI_ENTRY_CALL, v.edit, SCNR_LIST_NAME, rename_typed);
    ui_entry_web_enter_ok();            /* a file's name */
}

/* DELETE: the first touch asks, the second does it */
static void on_delete(lv_event_t *e)
{
    lv_obj_t *k = lv_event_get_current_target(e);
    char w[80], t[120];

    if (!v.sure) {
        v.sure = 1;
        ui_tile_style(k, UI_TILE_AMBER);
        lv_snprintf(t, sizeof t, "%s?", tr(STR_PRESET_DEL_KEY));
        lv_label_set_text(lv_obj_get_child(k, 0), t);
        lv_snprintf(t, sizeof t, words(T_LEAVES, w, sizeof w), v.edit, v.edit);
        lv_label_set_text(v.info[0], t);
        return;
    }
    asked(OP_DELETE, v.edit, "", scanner_file_delete(v.edit));
    panel_show(P_LISTS);
}

/* a key's second line, small, under its name */
static lv_obj_t *cell_detail(lv_obj_t *k, lv_obj_t *name, int w)
{
    lv_obj_t *l = ui_text(k, &ui_font_semi_12, UI_CYAN, "");

    lv_obj_align(name, LV_ALIGN_TOP_MID, 0, 4);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_width(l, w - 8);
    lv_obj_set_height(l, lv_font_get_line_height(&ui_font_semi_12));
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -3);
    return l;
}

/* the next of the nine keys: @of what (cell_of) */
static void cell(int *n, int of, const char *name)
{
    int w = (LV_HOR_RES - 16 - 12) / 3, i = (*n)++;
    lv_obj_t *t;

    if (i >= CELLS)
        return;
    v.cell[i] = key_on(v.panel, 8 + i % 3 * (w + 6), 6 + i / 3 * 48, w, 44, on_cell, (void *)(intptr_t)i);
    t = key_text(v.cell[i], name);
    v.cell_t[i] = of == CELL_NEW ? 0 : cell_detail(v.cell[i], t, w);
    v.cell_of[i] = (int8_t)of;
    v.cell_look[i] = -1;
}

/* SOURCE's keys, one of its views, over the page:
 *
 *   P_LISTS   [SCANNER][FIRE   ][TOWN   ]      P_SETS   MEMORY, BAND, the sets
 *             [RAIL   ][+ NEW  ][       ]      P_EDIT   the lists: which one?
 *             [       ][       ][       ]      P_ONE    RENAME, DELETE
 *             45 channels, about 7 s a pass    P_ADD    the lists: into which?
 *             [SETS][EDIT][ADD: 146.5200 FM][return] */
/* SOURCE's panel, its keys without what they say now: scanner_ui_update()
 * fills that in (and calls this itself, so this never calls it) */
static void panel_build(enum panel_mode mode)
{
    int n = 0, y = 188;
    char t[64], w[64];
    lv_obj_t *k;

    panel_shut();
    v.mode = mode;
    v.sure = 0;
    v.lists_n = lists.n;
    for (int i = 0; i < lists.n; i++)
        lv_snprintf(v.names[i], sizeof v.names[i], "%s", lists.l[i].name);
    memset(v.cell, 0, sizeof v.cell);
    memset(v.cell_t, 0, sizeof v.cell_t);
    memset(v.cell_of, -1, sizeof v.cell_of);
    v.panel = ui_box(v.root, 0, v.top, LV_HOR_RES, 226);
    ui_panel_style(v.panel, 0, UI_PANEL, UI_PANEL, UI_EDGE);
    lv_obj_add_flag(v.panel, LV_OBJ_FLAG_CLICKABLE);    /* the page under it takes no touch */
    for (int i = 0; i < 2; i++) {
        v.info[i] = ui_text(v.panel, &ui_font_semi_14, i ? UI_AMBER : UI_CYAN, "");
        lv_obj_set_pos(v.info[i], 10, 150 + 18 * i);
        lv_label_set_long_mode(v.info[i], LV_LABEL_LONG_DOT);
        lv_obj_set_size(v.info[i], LV_HOR_RES - 20, lv_font_get_line_height(&ui_font_semi_14));
    }
    if (mode == P_SETS) {
        for (int kind = SCNR_SRC_MEM; kind < SCNR_SRC_SET + SCNR_SET_N; kind++)
            if (kind < SCNR_SRC_SET || scanner_set_name(kind - SCNR_SRC_SET, plan()))
                cell(&n, CELL_SRC + kind, source_name(kind));
    } else if (mode == P_ONE) {
        k = ui_text(v.panel, &ui_font_bold_28, UI_FG, v.edit);
        lv_obj_set_pos(k, 10, 10);
        key_text(key_on(v.panel, 8, 54, 150, 44, on_rename, 0), tr(STR_MENU_ED_RENAME));
        key_text(key_on(v.panel, 164, 54, 150, 44, on_delete, 0), tr(STR_PRESET_DEL_KEY));
    } else {
        for (int i = 0; i < lists.n; i++)
            if (mode != P_ADD || add_may(i))
                cell(&n, i, lists.l[i].name);
        if (mode == P_LISTS && lists.n < SCNR_LISTS) {
            lv_snprintf(t, sizeof t, "+ %s", tr(STR_PRESET_NEW_KEY));
            cell(&n, CELL_NEW, t);
        }
    }
    if (mode == P_LISTS || mode == P_SETS) {
        key_text(key_on(v.panel, 8, y, 92, 36, on_other, 0), words(mode == P_LISTS ? T_SETS : T_LISTS, w, sizeof w));
        key_text(key_on(v.panel, 104, y, 80, 36, on_edit, 0), tr(STR_PRESET_EDIT_KEY));
        add_pick();
        if (s.add.hz)
            add_what(w, sizeof w);
        else
            w[0] = 0;
        lv_snprintf(t, sizeof t, w[0] ? "%s: %s" : "%s", tr(STR_WLAN_ADD), w);
        key_text(key_on(v.panel, 188, y, 190, 36, on_add, 0), t);
    }
    ui_return_icon(key_on(v.panel, LV_HOR_RES - 10 - UI_POPUP_RETURN_W, y, UI_POPUP_RETURN_W, UI_POPUP_RETURN_H,
                          on_panel_return, 0));
}

static void panel_show(enum panel_mode mode)
{
    panel_build(mode);
    scanner_ui_update();
}

static void on_source(lv_event_t *e)
{
    (void)e;
    if (!v.panel)
        panel_show(s.src.kind == SCNR_SRC_FILE ? P_LISTS : P_SETS);
}

static lv_obj_t *line(int y, const lv_font_t *font, uint32_t colour)
{
    lv_obj_t *l = ui_text(v.root, font, colour, "");

    lv_obj_set_pos(l, 10, y);
    return l;
}

void scanner_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *k;

    memset(&v, 0, sizeof v);
    memset(v.look, -1, sizeof v.look);
    memset(v.colour, 0xFF, sizeof v.colour);
    v.root = root;
    v.exit = exit;
    v.top = top;
    if (!s.m) {                         /* not running: where the radio is now */
        s.was_hz = radio.hz;
        s.was_mode = radio.mode;
    }
    v.status = line(top + 2, &ui_font_bold_16, UI_AMBER);
    v.name = line(top + 18, &ui_font_bold_28, UI_FG);
    v.detail = line(top + 52, &ui_font_semi_14, UI_CYAN);
    lv_label_set_long_mode(v.detail, LV_LABEL_LONG_DOT);        /* a list's name too: not under ALL ON */
    lv_obj_set_size(v.detail, LV_HOR_RES - 20, lv_font_get_line_height(&ui_font_semi_14));
    v.ids = line(top + 70, &ui_font_semi_14, UI_FG);
    for (int g = 0; g < SCNR_GROUPS; g++) {
        v.group[g] = key(8 + g * 58, top + 90, 56, 28, on_group, (void *)(intptr_t)g);
        v.group_text[g] = ui_text(v.group[g], &ui_font_semi_12, UI_FG, "");
        lv_obj_center(v.group_text[g]);
        lv_obj_add_flag(v.group[g], LV_OBJ_FLAG_HIDDEN);
    }
    /* at the right of the channel: what is scanned, and under it, only
     * while a group is off, the key that turns them all on */
    k = key(LV_HOR_RES - 112, top + 4, 104, 40, on_source, 0);
    v.source_text = ui_text(k, &ui_font_semi_12, UI_CYAN, "");
    lv_obj_align(v.source_text, LV_ALIGN_BOTTOM_MID, 0, -3);
    lv_obj_align(ui_text(k, &ui_font_bold_16, UI_FG, tr(STR_SCANNER_SOURCE)), LV_ALIGN_TOP_MID, 0, 3);
    v.all_on = key(LV_HOR_RES - 142, top + 50, 134, 34, on_all_on, 0);
    ui_tile_style(v.all_on, UI_TILE_AMBER);
    v.all_on_text = key_text(v.all_on, "");
    lv_obj_add_flag(v.all_on, LV_OBJ_FLAG_HIDDEN);
    /* the heard list, then the list's file on a line of its own above the
     * keys (2026-12-22: at the right of the list's head it ran over
     * "Nothing heard (receive only)" with the radio's longer path) */
    v.heard_head = line(top + 120, &ui_font_semi_12, UI_DIM);
    for (int i = 0; i < SCNR_RECENT; i++)
        v.heard[i] = line(top + 133 + i * 13, &ui_font_semi_12, UI_FG);
    v.source = line(top + 133 + SCNR_RECENT * 13, &ui_font_semi_12, UI_DIM);
    lv_label_set_long_mode(v.source, LV_LABEL_LONG_DOT);
    lv_obj_set_width(v.source, LV_HOR_RES - 20);
    v.run_text = key_text(key(8, top + 188, 64, 36, on_run, 0), "");
    v.hold_key = key(76, top + 188, 58, 36, on_hold, 0);
    key_text(v.hold_key, tr(STR_SCANNER_HOLD));
    key_text(key(138, top + 188, 56, 36, on_skip, 0), tr(STR_SCANNER_SKIP));
    key_text(key(198, top + 188, 82, 36, on_lockout, 0), tr(STR_SCANNER_LOCKOUT));
    v.unlock_text = key_text(key(284, top + 188, 90, 36, on_unlock, 0), "");
    k = key(LV_HOR_RES - 10 - UI_POPUP_RETURN_W, top + 188, UI_POPUP_RETURN_W, UI_POPUP_RETURN_H, on_return, 0);
    ui_return_icon(k);
    begin();                            /* already running: as it is */
    scanner_ui_update();
}

static void set_text(lv_obj_t *l, const char *t)
{
    if (strcmp(lv_label_get_text(l), t))
        lv_label_set_text(l, t);
}

static void set_colour(lv_obj_t *l, uint32_t *now, uint32_t c)
{
    if (*now != c) {
        *now = c;
        lv_obj_set_style_text_color(l, ui_c(c), 0);
    }
}

static void set_look(lv_obj_t *o, int8_t *now, int look)
{
    if (*now != look) {
        *now = (int8_t)look;
        ui_tile_style(o, (enum ui_tile_look)look);
    }
}

/* one reception, short, for the page */
static void heard_text(char *t, int size, const struct scanner_heard *h)
{
    char when[12] = "--:--:--", ids[32] = "";

    if (h->date)
        lv_snprintf(when, sizeof when, "%02u:%02u:%02u", (unsigned)(h->sod / 3600), (unsigned)(h->sod / 60 % 60),
                    (unsigned)(h->sod % 60));
    if (h->crypt)
        lv_snprintf(ids, sizeof ids, "  %s", tr(STR_SCANNER_ENCRYPTED));
    else if (h->ids)
        lv_snprintf(ids, sizeof ids, h->to_group ? "  TG %u" : "  -> %u", (unsigned)h->dst);
    lv_snprintf(t, size, "%s  %u.%04u  %s  %s  %u s%s", when, (unsigned)(h->hz / 1000000),
                (unsigned)(h->hz / 100 % 10000), h->group, h->name, (unsigned)h->len_s, ids);
}

/* "45 channels, about 7 s a pass" */
static void pass_text(char *t, int size)
{
    char w[64];

    lv_snprintf(t, size, words(T_PASS, w, sizeof w), s.count, scanner_pass_s(s.count, s.m ? scanner_count_dv(&s.m->sc) : 0));
}

/* a list that is on and was not read: why, into @t: 1 */
static int bad_text(char *t, int size)
{
    const struct scanner_mem *m = s.m;
    char n[SCNR_LIST_NAME + 5];

    if (!m || m->bad_list < 0 || m->bad_list >= lists.n)
        return 0;
    lv_snprintf(n, sizeof n, "%s.CSV", lists.l[m->bad_list].name);
    if (m->bad_why == SCNR_R_NOFILE)
        lv_snprintf(t, size, "%s: %s", n, tr(STR_STN_ST_NOFILE));
    else
        lv_snprintf(t, size, m->bad_why == SCNR_R_BIG ? tr(STR_RPTDIR_TOO_BIG) : tr(STR_RPTDIR_CARD_ERROR), n);
    return 1;
}

static void update_status(uint32_t now, const struct scanner_ch *c)
{
    struct scanner_mem *m = s.m;
    char t[96];
    uint32_t colour = UI_AMBER;
    const char *st;

    if (!m) {
        st = v.no_channels ? tr(STR_SCANNER_NO_CHANNELS) : tr(STR_SCANNER_STOPPED);
        colour = v.no_channels ? UI_RED : UI_DIM;
    } else if (!s.started) {
        st = tr(STR_SCANNER_LOADING);
    } else if ((int32_t)(s.note_until - now) > 0) {
        st = s.note ? tr(STR_SCANNER_OTHER_CODE) : tr(STR_SCANNER_ENCRYPTED);
        colour = UI_RED;
    } else if (m->sc.state == SCNR_EMPTY) {
        st = tr(STR_SCANNER_NOTHING_TO_SCAN);
        colour = UI_RED;
    } else if (scan_look_sql_open(radio.mode, radio.sql, radio_sql_reading(radio.mode))) {
        st = tr(STR_SCAN_SQL_OPEN_SCAN_STOPS);  /* it stays on a channel with nothing on it: why, and the way out (#286) */
    } else if (m->sc.state == SCNR_RECEIVING) {
        st = m->sc.hold ? tr(STR_SCANNER_HOLD) : c && (c->flags & SCNR_PRI) ? tr(STR_SCANNER_PRIORITY)
                                                                         : tr(STR_SCANNER_RECEIVING);
        colour = UI_GREEN;
    } else {
        st = m->sc.hold ? tr(STR_SCANNER_HOLD) : tr(STR_SCANNER_SCANNING);
    }
    set_text(v.status, st);
    set_colour(v.status, &v.colour[SCNR_GROUPS], colour);
    if (!m) {
        if (v.no_channels && s.src.kind == SCNR_SRC_FILE && !scanner_keep_on(&lists))
            words(T_NONE, t, sizeof t);
        else if (v.no_channels && s.src.kind == SCNR_SRC_FILE)
            lv_snprintf(t, sizeof t, tr(STR_SCANNER_NO_FILE), scanner_file_path());
        else if (v.no_channels && s.src.kind == SCNR_SRC_MEM)
            lv_snprintf(t, sizeof t, "%s", tr(STR_SCAN_NO_CHANNELS_MENU_MEMORY));
        else
            t[0] = 0;
    } else if (!s.started) {
        lv_snprintf(t, sizeof t, "%s", scanner_file_path());
    } else if (s.src.kind != SCNR_SRC_FILE) {
        char n[64];

        pass_text(n, sizeof n);
        if (s.src.kind == SCNR_SRC_BAND) {
            char b[40];

            scanner_band_text(b, sizeof b, &s.src);
            lv_snprintf(t, sizeof t, "%s %s: %s", b, memory_mode_name(s.src.mode), n);
        } else {
            lv_snprintf(t, sizeof t, "%s: %s", source_name(s.src.kind), n);
        }
    } else if (bad_text(t, sizeof t)) {         /* (none read at all: the memories are used) */
        ;
    } else if (m->list.n_from) {
        char n[64], w[64];

        source_short(w, sizeof w);
        pass_text(n, sizeof n);
        lv_snprintf(t, sizeof t, "%s: %s", w, n);
        if (m->list.bad) {
            lv_snprintf(n, sizeof n, words(T_LEFT, w, sizeof w), m->list.bad);
            lv_snprintf(t + strlen(t), sizeof t - strlen(t), ". %s", n);
        }
    } else {
        lv_snprintf(t, sizeof t, tr(STR_SCANNER_FROM_MEMORY), m->list.n);
    }
    set_text(v.source, t);
}

static const char *kind_text(int kind)
{
    return kind == SCNR_K_VOICE ? tr(STR_SCANNER_VOICE) : kind == SCNR_K_DATA ? tr(STR_SCANNER_DATA)
         : kind == SCNR_K_NOSYNC ? tr(STR_SCANNER_NO_SYNC) : "";
}

static void update_channel(const struct scanner_ch *c)
{
    struct scanner_mem *m = s.m;
    char t[80], code[SCNR_CODE_TEXT], ids[40] = "";

    set_text(v.name, c ? c->name : "");
    if (c) {
        scanner_code_text(code, c->mode, scanner_cur_code(&m->sc));      /* the channel's own, if it has one */
        /* (several lists on: which one it is in, before its group) */
        lv_snprintf(t, sizeof t, "%u.%06u MHz  %s%s  %s%s%s%s%s%s", (unsigned)(c->hz / 1000000), (unsigned)(c->hz % 1000000),
                    c->flags & SCNR_AUTO ? "AUTO " : "", memory_mode_name(scanner_ch_mode(c)),
                    several() ? scanner_from_group(&m->list, c->group)->name : "", several() ? ": " : "",
                    m->list.group[c->group], c->flags & SCNR_PRI ? "  PRI" : "", code[0] ? "  " : "", code);
    } else {
        t[0] = 0;
    }
    set_text(v.detail, t);
    t[0] = 0;
    if (c && s.in_rx && s.rx.hz == c->hz) {
        /* what is heard: the code, the kind, the IDs */
        scanner_code_text(code, s.rx.mode, s.rx.code);
        if (s.rx.ids)
            lv_snprintf(ids, sizeof ids, s.rx.to_group ? tr(STR_SCANNER_TG_FROM) : tr(STR_SCANNER_TO_FROM),
                        (unsigned)s.rx.dst, (unsigned)s.rx.src);
        lv_snprintf(t, sizeof t, "%s%s%s%s%s", code, code[0] && s.rx.kind ? "  " : "", kind_text(s.rx.kind),
                    (code[0] || s.rx.kind) && ids[0] ? "  " : "", ids);
    }
    set_text(v.ids, t);
}

/* SOURCE's keys and its two lines, as things are now */
static void update_panel(void)
{
    const struct scanner_list *l = s.m && s.started ? &s.m->list : 0;
    char t[96], w[64];
    int old = v.lists_n != lists.n || (v.mode == P_ONE && scanner_keep_find(&lists, v.edit) < 1);

    for (int i = 0; i < CELLS && !old; i++)
        old = cell_old(i);
    if (old)
        panel_build(v.mode == P_ONE ? P_EDIT : v.mode);
    for (int i = 0; i < CELLS; i++) {
        int c = v.cell_of[i], kind = c - CELL_SRC, on;
        const struct scanner_from *f;

        if (c < 0 || !v.cell[i])
            continue;
        if (kind == SCNR_SRC_MEM || kind == SCNR_SRC_BAND)
            on = s.src.kind == kind;
        else
            on = s.src.kind == SCNR_SRC_FILE && (c < CELL_SRC ? lists.l[c].on : lists.sets >> (kind - SCNR_SRC_SET) & 1);
        set_look(v.cell[i], &v.cell_look[i], on && v.mode != P_EDIT && v.mode != P_ADD ? UI_TILE_CYAN : UI_TILE_NORMAL);
        f = l && on ? scanner_from_id(l, c < CELL_SRC ? c : SCNR_LISTS + kind - SCNR_SRC_SET) : 0;
        t[0] = 0;
        if (kind == SCNR_SRC_BAND)
            scanner_band_text(t, sizeof t, &s.src);
        else if (!on)
            lv_snprintf(t, sizeof t, "%s", kind == SCNR_SRC_MEM ? "" : tr(STR_SCAN_OFF));
        else if (kind == SCNR_SRC_MEM || f)
            lv_snprintf(t, sizeof t, tr(STR_SCAN_CHANNEL), f ? f->n : l ? l->n : 0, (f ? f->n : l ? l->n : 0) == 1 ? "" : "s");
        else if (l)
            lv_snprintf(t, sizeof t, "%s", tr(STR_STN_ST_NOFILE));
        set_text(v.cell_t[i], t);
    }
    if (v.mode == P_ONE)
        return;
    t[0] = 0;
    if (v.mode == P_EDIT) {
        words(T_TOUCH, t, sizeof t);
    } else if (v.mode == P_ADD) {
        char a[32];

        add_what(a, sizeof a);
        lv_snprintf(t, sizeof t, words(T_WHICH, w, sizeof w), a);
    } else if (s.src.kind == SCNR_SRC_FILE && !scanner_keep_on(&lists) && !lists.sets) {
        words(T_NONE, t, sizeof t);
    } else if (l) {
        pass_text(t, sizeof t);
    } else if (s.m || v.again) {
        lv_snprintf(t, sizeof t, "%s", tr(STR_SCANNER_LOADING));
    }
    set_text(v.info[0], t);
    t[0] = 0;
    if (v.mode <= P_SETS && !bad_text(t, sizeof t) && l && l->bad)
        lv_snprintf(t, sizeof t, words(T_LEFT, w, sizeof w), l->bad);
    set_text(v.info[1], t);
}

void scanner_ui_update(void)
{
    struct scanner_mem *m;
    const struct scanner_ch *c;
    char t[96];
    int off;

    if (!v.root)
        return;
    add_poll();
    if (v.again && !s.m && scanner_file_state() == SCNR_F_IDLE) {
        v.again = 0;
        begin();
    }
    m = s.m;
    c = m && s.started ? scanner_cur(&m->sc) : 0;
    update_status(now_ms(), c);
    update_channel(c);
    for (int i = 0; i < SCNR_GROUPS; i++) {
        int g = tile_group(i), next = several() && i == TILE_NEXT, on = next || (g >= 0 && m->sc.on[g]);

        if (g < 0 && !next) {
            lv_obj_add_flag(v.group[i], LV_OBJ_FLAG_HIDDEN);
            continue;
        }
        lv_obj_remove_flag(v.group[i], LV_OBJ_FLAG_HIDDEN);
        set_text(v.group_text[i], next ? part_shown()->name : m->list.group[g]);
        set_look(v.group[i], &v.look[i], next ? UI_TILE_NORMAL : on ? UI_TILE_CYAN : UI_TILE_OFF);
        set_colour(v.group_text[i], &v.colour[i], next ? UI_CYAN : on ? UI_FG : UI_AMBER);
        lv_obj_set_style_text_decor(v.group_text[i], on ? LV_TEXT_DECOR_NONE : LV_TEXT_DECOR_STRIKETHROUGH, 0);
    }
    off = m && s.started ? scanner_groups_off(&m->sc) : 0;
    lv_obj_set_width(v.detail, off ? LV_HOR_RES - 20 - 134 - 4 : LV_HOR_RES - 20);
    if (off) {
        lv_snprintf(t, sizeof t, tr(STR_SCANNER_GROUPS_OFF), off);
        set_text(v.all_on_text, t);
        lv_obj_remove_flag(v.all_on, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(v.all_on, LV_OBJ_FLAG_HIDDEN);
    }
    source_short(t, sizeof t);
    set_text(v.source_text, t);
    set_text(v.heard_head, m && m->n_recent ? tr(STR_SCANNER_HEARD) : tr(STR_SCANNER_NOTHING_HEARD));
    for (int i = 0; i < SCNR_RECENT; i++) {
        t[0] = 0;
        if (m && i < m->n_recent)
            heard_text(t, sizeof t, &m->recent[i]);
        set_text(v.heard[i], t);
    }
    set_text(v.run_text, m ? tr(STR_SCANNER_STOP) : tr(STR_SCANNER_START));
    set_look(v.hold_key, &v.look[SCNR_GROUPS], m && s.started && m->sc.hold ? UI_TILE_AMBER : UI_TILE_NORMAL);
    lv_snprintf(t, sizeof t, tr(STR_SCANNER_UNLOCK), m && s.started ? scanner_locked(&m->sc) : 0);
    set_text(v.unlock_text, t);
    if (v.panel)
        update_panel();
}

void scanner_ui_closed(void)
{
    v.root = 0;
    v.panel = 0;                        /* gone with the page */
    v.again = 0;
    if (s.m && !s.started)
        scanner_ui_stop();              /* still reading: not wanted now */
}

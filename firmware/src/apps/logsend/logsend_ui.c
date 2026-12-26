/* LOG SEND: the CERTIFICATES screens. See logsend_ui.h. One page root, a
 * small screen state machine (rebuilt on each change); the list reads the
 * card store, LOAD NEW walks B5.4's steps. English text here; the str_id
 * table and Japanese come with the "Register LOG SEND" commit. Receive side
 * only: nothing keys, tunes or contacts a service. */
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"

#include "app_kit.h"
#include "cert_flow.h"
#include "cert_recv.h"
#include "cert_store.h"
#include "kit_page.h"
#include "popup.h"
#include "theme.h"

#define KEY_X   (LV_HOR_RES - 92)
#define KEY_W   88
#define KEY_H   30
#define KEY_GAP 5

enum {                                  /* the screens (B5.4) */
    SC_LIST,                            /* 0: CERTIFICATES */
    SC_DETAIL,                          /* 0a: one certificate's fields, REMOVE */
    SC_LOAD,                            /* 1: LOAD A CERTIFICATE (where) */
    SC_WEB,                             /* 1a: WAITING FOR THE FILE */
    SC_HELP                             /* the TQSL steps */
};

static struct {
    lv_obj_t *root;
    int top;
    void (*exit)(void);
    int sc;
    int built;
    struct cert_io io;

    struct cert_recv recv;              /* the web upload window (16 kB .bss) */
    uint32_t web_opened_ms;
    lv_obj_t *web_secs;                 /* the WAITING screen's countdown line */

    /* the list, read by the gui pump a little at a time is overkill for 8;
     * here it reads all eight on entry (a few small files) */
    struct cert_rec recs[CERT_SLOTS];
    int used[CERT_SLOTS];
    int n;
    int list_err;

    int detail_slot;                    /* the certificate SC_DETAIL shows */
    int detail_confirm;                 /* REMOVE tapped once: a second deletes */
} u;

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

/* ---- small UI helpers (the prop_ui idioms) ---- */

static lv_obj_t *key(int x, int y, int w, int h, const char *text, lv_event_cb_t cb)
{
    lv_obj_t *k = ui_box(u.root, x, y, w, h);
    lv_obj_t *l;

    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    if (cb)
        lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    l = ui_text(k, &ui_font_semi_12, UI_FG, text);
    lv_obj_center(l);
    return k;
}

static void label(int x, int y, const lv_font_t *f, uint32_t c, const char *t)
{
    lv_obj_t *l = ui_text(u.root, f, c, t);
    lv_obj_set_pos(l, x, y);
}

static void return_key(void (*on)(lv_event_t *))
{
    lv_obj_t *k = ui_box(u.root, KEY_X, UI_PAGE_RETURN_Y, KEY_W, UI_POPUP_RETURN_H);
    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on, LV_EVENT_CLICKED, 0);
    ui_return_icon(k);
}

static void go(int sc);

static void on_return(lv_event_t *e)
{
    (void)e;
    if (u.sc == SC_LIST) {
        if (u.exit)
            u.exit();
    } else if (u.sc == SC_WEB) {
        cert_recv_close(&u.recv);
        go(SC_LOAD);
    } else {
        go(SC_LIST);
    }
}

/* ---- the list screen (B5.4 screen 0) ---- */

static void read_list(void)
{
    u.n = cert_store_list(&u.io, u.recs, u.used, &u.list_err);
}

static const char *row_tail(const struct cert_rec *r, struct cert_date today, char *buf, int cap)
{
    switch (cert_row_kind(&r->f, today)) {
    case CERT_ROW_DAYS_LEFT: {
        int32_t d = cert_days_to_expiry(&r->f, today);
        lv_snprintf(buf, cap, "%ld days left %s", (long)d, cert_row_bang(&r->f, today) ? "!" : "");
        break;
    }
    case CERT_ROW_QSO_TO:
        lv_snprintf(buf, cap, "QSOs to %04u-%02u-%02u", r->f.qso_to.y, r->f.qso_to.m, r->f.qso_to.d);
        break;
    default:
        lv_snprintf(buf, cap, "to %04u-%02u-%02u", r->f.valid_to.y, r->f.valid_to.m, r->f.valid_to.d);
        break;
    }
    return buf;
}

static void on_load_new(lv_event_t *e)
{
    (void)e;
    go(SC_LOAD);
}

static void on_row(lv_event_t *e)
{
    int slot = (int)(intptr_t)lv_event_get_user_data(e);

    u.detail_slot = slot;
    u.detail_confirm = 0;
    go(SC_DETAIL);
}

/* a tappable certificate row: the whole strip, the text over it, the slot in
 * the callback's user data */
static void cert_row(int y, int slot, const char *line)
{
    lv_obj_t *row = ui_box(u.root, 2, y, LV_HOR_RES - 100, 18);
    lv_obj_t *l;

    ui_tile_style(row, UI_TILE_NORMAL);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(row, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)slot);
    l = ui_text(row, &ui_font_semi_12, UI_FG, line);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 4, 0);
}

static void build_list(void)
{
    struct cert_date today = { 0, 0, 0 };   /* the real date comes from the clock later */
    int y, i, free_slots = 0;

    label(4, u.top + 2, &ui_font_semi_14, UI_FG, "CERTIFICATES");

    read_list();
    if (u.list_err && u.n < 0) {
        label(4, u.top + 26, &ui_font_semi_12, UI_AMBER, "Could not read the card.");
    } else if (u.n == 0) {
        label(4, u.top + 28, &ui_font_semi_12, UI_DIM,
              "No certificate loaded yet.");
        label(4, u.top + 46, &ui_font_semi_10, UI_DIM,
              "Load the .p12 that TQSL saves. Tap LOAD NEW.");
    } else {
        y = u.top + 24;
        for (i = 0; i < CERT_SLOTS; i++) {
            char line[72], tail[40];
            if (!u.used[i])
                continue;
            row_tail(&u.recs[i], today, tail, sizeof tail);
            lv_snprintf(line, sizeof line, "%-10s DXCC %ld   %s",
                   (const char *)u.recs[i].f.call, (long)u.recs[i].f.dxcc, tail);
            cert_row(y, i, line);
            y += 20;
        }
        label(4, y + 2, &ui_font_semi_10, UI_DIM,
              "Tap a certificate for its details. Locked: the passphrase is asked when you send.");
    }
    for (i = 0; i < CERT_SLOTS; i++)
        if (!u.used[i])
            free_slots++;

    /* the keys: LOAD NEW while there is a free slot; when all 8 are full,
     * a plain line telling the operator what to do instead (B5.3) */
    if (u.n >= 0 && free_slots > 0)
        key(KEY_X, u.top + 2, KEY_W, KEY_H, "LOAD NEW", on_load_new);
    if (u.n >= CERT_SLOTS) {
        label(4, UI_PAGE_RETURN_Y - 16, &ui_font_semi_10, UI_AMBER,
              "All 8 slots are full. REMOVE one before loading another.");
    }
    return_key(on_return);
}

/* ---- one certificate's details, with REMOVE (B5.4 screen 0, B5.5) ---- */

static void date_line(char *out, int cap, const char *tag, struct cert_date a, struct cert_date b)
{
    char ea[16], eb[16];

    if (a.y)
        lv_snprintf(ea, sizeof ea, "%04u-%02u-%02u", a.y, a.m, a.d);
    else
        lv_snprintf(ea, sizeof ea, "--");
    if (b.y)
        lv_snprintf(eb, sizeof eb, "%04u-%02u-%02u", b.y, b.m, b.d);
    else
        lv_snprintf(eb, sizeof eb, "open");
    lv_snprintf(out, cap, "%s %s to %s", tag, ea, eb);
}

static void on_remove(lv_event_t *e)
{
    (void)e;
    if (!u.detail_confirm) {
        u.detail_confirm = 1;
        kit_note("Tap REMOVE again to delete this certificate");
        return;
    }
    if (cert_store_remove(&u.io, u.detail_slot) == 0)
        kit_note("Certificate removed; its key was wiped");
    else
        kit_note("Could not remove it (card error)");
    go(SC_LIST);
}

static void build_detail(void)
{
    const struct cert_rec *r = &u.recs[u.detail_slot];
    struct cert_date today = { 0, 0, 0 };
    char line[80];
    int y = u.top + 24;

    label(4, u.top + 2, &ui_font_semi_14, UI_FG, (const char *)r->f.call);
    lv_snprintf(line, sizeof line, "DXCC entity %ld", (long)r->f.dxcc);
    label(4, y, &ui_font_semi_12, UI_FG, line);
    y += 18;
    date_line(line, sizeof line, "Valid", r->f.valid_from, r->f.valid_to);
    label(4, y, &ui_font_semi_12, UI_FG, line);
    y += 18;
    date_line(line, sizeof line, "QSOs ", r->f.qso_from, r->f.qso_to);
    label(4, y, &ui_font_semi_12, UI_FG, line);
    y += 18;
    lv_snprintf(line, sizeof line, "Issuer: %s   Station: %s",
                r->f.issuer_is_arrl ? "ARRL LoTW" : "not the ARRL (test)",
                r->profile[0] ? r->profile : "--");
    label(4, y, &ui_font_semi_10, r->f.issuer_is_arrl ? UI_DIM : UI_AMBER, line);
    y += 16;
    if (r->serial[0]) {
        lv_snprintf(line, sizeof line, "Serial %s", r->serial);
        label(4, y, &ui_font_semi_10, UI_DIM, line);
        y += 16;
    }
    /* a renewal note if it is near or past expiry (B5.5) */
    {
        int32_t d = cert_days_to_expiry(&r->f, today);
        if (today.y && cert_renewal_level(d) == 2) {
            if (d <= 0)
                label(4, y, &ui_font_semi_10, UI_AMBER, "Expired: renew in TQSL, then load the new .p12.");
            else
                lv_snprintf(line, sizeof line, "Renew soon: %ld days left.", (long)d),
                    label(4, y, &ui_font_semi_10, UI_AMBER, line);
        }
    }

    key(KEY_X, u.top + 2, KEY_W, KEY_H, u.detail_confirm ? "REMOVE?" : "REMOVE", on_remove);
    label(4, UI_PAGE_RETURN_Y - 14, &ui_font_semi_10, UI_DIM,
          "REMOVE wipes the sealed key, then deletes it. Locked until you send.");
    return_key(on_return);
}

/* ---- LOAD A CERTIFICATE: where is the file? (B5.4 screen 1) ---- */

static void on_web(lv_event_t *e)
{
    (void)e;
    go(SC_WEB);
}

static void on_card(lv_event_t *e)
{
    (void)e;
    go(SC_LIST);                        /* the card file finder is built next (SC_CARD) */
}

static void on_help(lv_event_t *e)
{
    (void)e;
    go(SC_HELP);
}

static void build_load(void)
{
    label(4, u.top + 2, &ui_font_semi_14, UI_FG, "LOAD A CERTIFICATE");
    label(LV_HOR_RES - 120, u.top + 4, &ui_font_semi_10, UI_DIM, "step 1 of 6");

    key(4, u.top + 26, 220, KEY_H, "FROM THE WEB PAGE", on_web);
    label(232, u.top + 32, &ui_font_semi_10, UI_DIM, "phone or PC on this Wi-Fi");
    key(4, u.top + 26 + KEY_H + KEY_GAP, 220, KEY_H, "ON THE CARD", on_card);
    label(232, u.top + 32 + KEY_H + KEY_GAP, &ui_font_semi_10, UI_DIM, "a .p12 in the SHACKBOX folder");

    label(4, u.top + 26 + 2 * (KEY_H + KEY_GAP) + 4, &ui_font_semi_10, UI_DIM,
          "You need the .p12 TQSL saves: Save Callsign Certificate to File.");
    key(KEY_X, u.top + 26 + 2 * (KEY_H + KEY_GAP), KEY_W, KEY_H, "HELP", on_help);
    return_key(on_return);
}

/* ---- WAITING FOR THE FILE (the web way) ---- */

static void build_web(void)
{
    label(4, u.top + 2, &ui_font_semi_14, UI_FG, "WAITING FOR THE FILE");
    label(4, u.top + 28, &ui_font_semi_12, UI_FG,
          "On a phone or PC on this Wi-Fi open the radio's");
    label(4, u.top + 46, &ui_font_semi_12, UI_CYAN, "web page and choose /cert, then your .p12 file.");
    label(4, u.top + 70, &ui_font_semi_10, UI_DIM,
          "The password is NOT typed there. You type it here.");
    /* the live countdown, refreshed by logsend_ui_update */
    u.web_secs = ui_text(u.root, &ui_font_semi_12, UI_AMBER, "");
    lv_obj_set_pos(u.web_secs, 4, u.top + 94);
    return_key(on_return);              /* CANCEL */
}

/* ---- HELP: the TQSL steps (B5.2) ---- */

static void build_help(void)
{
    label(4, u.top + 2, &ui_font_semi_14, UI_FG, "GET THE .p12 FROM TQSL");
    label(4, u.top + 26, &ui_font_semi_10, UI_FG,
          "1. In TQSL open Callsign Certificates and click your call.");
    label(4, u.top + 42, &ui_font_semi_10, UI_FG,
          "2. Callsign Certificate menu: Save Callsign Certificate to File.");
    label(4, u.top + 58, &ui_font_semi_10, UI_FG,
          "3. Type a passphrase (do NOT leave it blank). Remember it.");
    label(4, u.top + 74, &ui_font_semi_10, UI_FG,
          "4. Load the .p12 here by the web page or the card.");
    label(4, u.top + 94, &ui_font_semi_10, UI_DIM,
          "Use plain English letters and digits the radio keyboard has.");
    return_key(on_return);
}

/* ---- the screen switch ---- */

static void rebuild(void)
{
    lv_obj_clean(u.root);
    u.web_secs = 0;
    switch (u.sc) {
    case SC_LIST:   build_list();   break;
    case SC_DETAIL: build_detail(); break;
    case SC_LOAD:   build_load();   break;
    case SC_WEB:    build_web();    break;
    case SC_HELP:   build_help();   break;
    default:        build_list();   break;
    }
}

static void go(int sc)
{
    if (sc == SC_WEB) {
        cert_recv_open(&u.recv, now_ms());
        u.web_opened_ms = now_ms();
    }
    u.sc = sc;
    rebuild();
}

/* ---- kit page hooks ---- */

void logsend_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    memset(&u, 0, sizeof u);
    u.root = root;
    u.top = top;
    u.exit = exit;
    cert_store_card_io(&u.io);
    cert_recv_init(&u.recv);
    u.built = 1;
    go(SC_LIST);
}

void logsend_ui_update(void)
{
    if (!u.built)
        return;
    if (u.sc == SC_WEB) {
        uint32_t secs;
        char line[48];

        cert_recv_tick(&u.recv, now_ms());      /* shut the window if it timed out */
        secs = cert_recv_secs_left(&u.recv, now_ms());
        if (secs == 0) {                        /* the window closed: back to where-from */
            go(SC_LOAD);
            return;
        }
        if (u.web_secs) {
            lv_snprintf(line, sizeof line, "Window open -- %lu s left. CANCEL to stop.",
                        (unsigned long)secs);
            lv_label_set_text(u.web_secs, line);
        }
    }
}

void logsend_ui_closed(void)
{
    cert_recv_wipe(&u.recv);
    u.built = 0;
}

int logsend_ui_back(void)
{
    if (u.sc != SC_LIST) {
        if (u.sc == SC_WEB)
            cert_recv_close(&u.recv);
        go(u.sc == SC_WEB ? SC_LOAD : SC_LIST);
        return 1;
    }
    return 0;
}

void logsend_ui_status(char *out, int size)
{
    struct cert_io io;
    struct cert_rec recs[CERT_SLOTS];
    int used[CERT_SLOTS], e = 0, n;

    cert_store_card_io(&io);
    n = cert_store_list(&io, recs, used, &e);
    if (n < 0)
        lv_snprintf(out, size, "LOG SEND: the card could not be read (receive only, nothing sent)");
    else
        lv_snprintf(out, size, "LOG SEND: %d certificate%s loaded (receive only, nothing sent)",
               n, n == 1 ? "" : "s");
}

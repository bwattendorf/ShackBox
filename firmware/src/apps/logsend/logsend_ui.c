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
#include "cert_logic.h"
#include "cert_recv.h"
#include "cert_store.h"
#include "entry.h"
#include "fat.h"
#include "kit_page.h"
#include "lang.h"
#include "lib.h"
#include "logsend_load.h"
#include "logsend_queue.h"
#include "logsend_send.h"
#include "logsend_tq8.h"
#include "popup.h"
#include "sd_paths.h"
#include "settings.h"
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
    SC_HELP,                            /* the TQSL steps */
    SC_CARD,                            /* 1b: ON THE CARD, pick a .p12 */
    SC_LOOK,                            /* 2: the file is looked at (cert_file_message) */
    SC_PASS,                            /* 3: the TQSL password (radio-only keyboard) */
    SC_CONFIRM,                         /* 4: is this your certificate? */
    SC_LOCATION,                        /* 5: the station location profile */
    SC_SEAL,                            /* 6: protect it (passphrase / PIN) */
    SC_DONE,                            /* ready; offer to delete the card .p12 */
    SC_SEND,                            /* SEND: master + per-service switches, counts (C3) */
    SC_SEND_FIRST,                      /* the first-time "what is sent and to whom" page */
    SC_SEND_LIST                        /* what is waiting / held with the reason */
};

#define CARD_FILES_MAX 24               /* the most card files the finder lists */
#define SEAL_CAP       2048             /* the sealed key fits the card slot (cert_store_card CS_ZCAP) */
#define SEAL_ROUNDS    50000u           /* tq8 MIN_ROUNDS: about a second on the radio (B5.3) */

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

    /* the LOAD flow (B5.4 steps 2..6): the one candidate file, its fields and
     * the two passphrases live here; every way out wipes them. */
    struct logsend_load load;
    int look_msg;                       /* a CERT_MSG_* when SC_LOOK found a wrong file */
    char line1[80], line2[80];          /* SC_LOOK/SC_SEAL notes */

    /* the card file finder (SC_CARD) */
    struct {
        char name[16];                  /* 8.3 name */
        uint32_t dir;                   /* its directory cluster */
        uint32_t size;
    } files[CARD_FILES_MAX];
    int n_files;

    /* SC_SEAL: the method and the first passphrase while the second is typed */
    int seal_method;                    /* enum LS_SEAL_* */
    char seal_first[LOGSEND_PASS_MAX];  /* the passphrase typed once, awaiting the repeat (SECRET) */
    int pin_warned;                     /* the PIN warning accepted */
    uint8_t sealed[SEAL_CAP];

    /* the SEND side (C3) */
    struct ls_cfg cfg;                  /* the switches, from LOGSEND.CFG */
    uint8_t sta[2048];                  /* a window of LOG.STA, for the counts/list */
    uint32_t sta_len;
    int net_checked;                    /* the live checked-TLS link (0 with no Wi-Fi) */
    uint8_t have_login[LSVC_N];         /* a service's login or key is set */
    int clublog_key_missing;            /* the per-program Club Log key is not available */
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
static void rebuild(void);
static void wipe_flow(void);
static void look_file(void);

/* the return key / EXIT from screen @sc: where it goes, wiping the load
 * session's secrets whenever it leaves a screen that held the file or a
 * passphrase. Returns the screen to show, or -1 to leave the app. */
static int back_to(int sc)
{
    switch (sc) {
    case SC_LIST:                       return -1;      /* leave the app */
    case SC_WEB:    cert_recv_close(&u.recv); return SC_LOAD;
    case SC_CARD:
    case SC_HELP:                       return SC_LOAD;
    case SC_LOAD:
    case SC_DETAIL:                     return SC_LIST;
    case SC_SEND:
    case SC_SEND_FIRST:                 return SC_LIST;
    case SC_SEND_LIST:                  return SC_SEND;
    default:                            wipe_flow(); return SC_LIST;  /* LOOK..DONE: abandon */
    }
}

static void on_return(lv_event_t *e)
{
    int to = back_to(u.sc);

    (void)e;
    if (to < 0) {
        if (u.exit)
            u.exit();
    } else {
        go(to);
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

static void cfg_load(void);
static void sta_load(void);

static void on_send_enter(lv_event_t *e)
{
    (void)e;
    cfg_load();                         /* the switches from the card */
    sta_load();                         /* a window of LOG.STA for the counts */
    u.net_checked = 0;                  /* the live link; set by the radio when Wi-Fi is up */
    u.clublog_key_missing = 1;          /* no per-program Club Log key yet */
    go(SC_SEND);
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
    if (u.n < 0) {                      /* a card error (cert_store_list returns -1; err is the slot) */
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
    /* SEND to the log services (C3): below LOAD NEW */
    key(KEY_X, u.top + 2 + KEY_H + KEY_GAP, KEY_W, KEY_H, tr(STR_LOGSEND_SEND_KEY), on_send_enter);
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
    go(SC_CARD);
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

/* ---- the LOAD flow (B5.4 steps 2..6): LOOK, CONFIRM, LOCATION, SEAL, DONE,
 *      and the ON THE CARD finder. The candidate file and the two
 *      passphrases are in u.load; wipe_flow() clears them. ---- */

/* wipe every secret of the load session (both passphrases, the file bytes,
 * the fields, the half-typed seal passphrase) and the web buffer. Called on
 * finishing, abandoning, EXIT, an error, or the 5-minute time-out (B5.7). */
static void wipe_flow(void)
{
    logsend_load_reset(&u.load);
    memset(u.seal_first, 0, sizeof u.seal_first);
    u.look_msg = 0;
    u.seal_method = 0;
    u.pin_warned = 0;
    memset(u.sealed, 0, sizeof u.sealed);
    cert_recv_wipe(&u.recv);
}

/* the radio's station call (SET > My Station), for the CONFIRM check */
static void station_call(char *out, int cap)
{
    struct settings s;
    int i;

    settings_get(&s);
    for (i = 0; i < cap - 1 && i < (int)sizeof s.ft8_call && s.ft8_call[i]; i++)
        out[i] = s.ft8_call[i];
    out[i] = 0;
}

/* the certificates already loaded, as cert_fields for cert_confirm_flags */
static int loaded_fields(struct cert_fields *out)
{
    int i, n = 0;

    for (i = 0; i < CERT_SLOTS; i++)
        if (u.used[i])
            out[n++] = u.recs[i].f;
    return n;
}

/* the chosen file is in u.load.p12: look at it, then go on or explain (B5.5) */
static void look_file(void)
{
    int msg = logsend_look(u.load.p12, u.load.p12_len, u.load.from_card);

    u.look_msg = msg;
    if (msg == CERT_MSG_OK || (u.load.from_card && msg == CERT_MSG_NO_PASS))
        go(SC_PASS);                    /* ask the TQSL password next */
    else
        go(SC_LOOK);                    /* show why it is the wrong file */
}

/* ---- ON THE CARD: pick a .p12 (B5.4 step 1b) ---- */

struct find_ctx { uint32_t dir; };
static void on_found(const char *name, uint32_t size, int is_dir, void *ctx)
{
    struct find_ctx *fc = ctx;
    const char *dot = 0;
    int i;

    if (is_dir || u.n_files >= CARD_FILES_MAX)
        return;
    for (i = 0; name[i]; i++)
        if (name[i] == '.')
            dot = name + i;
    if (!dot)
        return;
    /* the certificate-ish kinds, so a wrong pick can be explained (B5.5) */
    if (strcmp(dot, ".P12") && strcmp(dot, ".TQ6") && strcmp(dot, ".TQ5") &&
        strcmp(dot, ".TQ8") && strcmp(dot, ".TBK") && strcmp(dot, ".PEM") &&
        strcmp(dot, ".CRT") && strcmp(dot, ".CER") && strcmp(dot, ".KEY"))
        return;
    for (i = 0; i < u.n_files; i++)     /* skip a name already seen */
        if (u.files[i].dir == fc->dir && !strcmp(u.files[i].name, name))
            return;
    for (i = 0; i < (int)sizeof u.files[0].name - 1 && name[i]; i++)
        u.files[u.n_files].name[i] = name[i];
    u.files[u.n_files].name[i] = 0;
    u.files[u.n_files].dir = fc->dir;
    u.files[u.n_files].size = size;
    u.n_files++;
}

static void scan_dir(uint32_t dir)
{
    struct find_ctx fc = { dir };
    fat_dir(dir, on_found, &fc);
}

static void find_card_files(void)
{
    uint32_t cl, sz;

    u.n_files = 0;
    scan_dir(0);                                        /* the card's top folder */
    if (fat_find_in(0, SDP_NEW_HOME, 1, &cl, &sz) == 0) /* \SHACKBOX */
        scan_dir(cl);
    if (sdp_new_dir(SDP_CONFIG, &cl) == 0)              /* \SHACKBOX\CONFIG */
        scan_dir(cl);
    if (sdp_old_dir(SDP_CONFIG, &cl) == 0)              /* \IC-705 */
        scan_dir(cl);
}

static void on_file(lv_event_t *e)
{
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    uint32_t cl, sz;
    int j;

    if (i < 0 || i >= u.n_files)
        return;
    if (fat_find_in(u.files[i].dir, u.files[i].name, 0, &cl, &sz) || sz > LOGSEND_P12_MAX ||
        fat_load(cl, sz, u.load.p12, LOGSEND_P12_MAX)) {
        kit_note("Could not read that file from the card");
        return;
    }
    u.load.p12_len = sz;
    u.load.from_card = 1;
    for (j = 0; j < (int)sizeof u.load.card_name - 1 && u.files[i].name[j]; j++)
        u.load.card_name[j] = u.files[i].name[j];
    u.load.card_name[j] = 0;
    look_file();
}

static void build_card(void)
{
    int i, y;

    label(4, u.top + 2, &ui_font_semi_14, UI_FG, "ON THE CARD");
    label(LV_HOR_RES - 120, u.top + 4, &ui_font_semi_10, UI_DIM, "step 1 of 6");
    find_card_files();
    if (u.n_files == 0) {
        label(4, u.top + 28, &ui_font_semi_12, UI_DIM, "No .p12 (or .tq6/.tq5) file found on the card.");
        label(4, u.top + 46, &ui_font_semi_10, UI_DIM,
              "Copy the .p12 TQSL saves to the card, or use the web page.");
    } else {
        y = u.top + 24;
        for (i = 0; i < u.n_files && y < UI_PAGE_RETURN_Y - 18; i++) {
            char line[64];
            lv_obj_t *row = ui_box(u.root, 2, y, LV_HOR_RES - 8, 18);
            lv_obj_t *l;
            ui_tile_style(row, UI_TILE_NORMAL);
            lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
            lv_obj_add_event_cb(row, on_file, LV_EVENT_CLICKED, (void *)(intptr_t)i);
            lv_snprintf(line, sizeof line, "%-13s %lu bytes", u.files[i].name, (unsigned long)u.files[i].size);
            l = ui_text(row, &ui_font_semi_12, UI_FG, line);
            lv_obj_align(l, LV_ALIGN_LEFT_MID, 4, 0);
            y += 20;
        }
        label(4, y + 2, &ui_font_semi_10, UI_DIM, "Tap your .p12. The radio looks at it, then asks its password.");
    }
    return_key(on_return);
}

/* ---- the file is looked at: a wrong file's message (B5.4 step 2, B5.5) ---- */

static const char *look_text(int msg)
{
    switch (msg) {
    case CERT_MSG_TQ6:        return "This is the certificate the ARRL sent you; it has no private key.";
    case CERT_MSG_TQ5:        return "This is a request to the ARRL, not a certificate.";
    case CERT_MSG_GZIP:       return "This is a signed log or a TQSL backup, not a certificate.";
    case CERT_MSG_PEM:        return "The radio needs the .p12 file that TQSL saves.";
    case CERT_MSG_OLD_FORMAT: return "Saved in TQSL's old format. Turn that off and save again.";
    case CERT_MSG_NO_PASS:    return "This .p12 has no password; load it on the card, not the web page.";
    default:                  return "Not a certificate file.";
    }
}

static const char *look_hint(int msg)
{
    switch (msg) {
    case CERT_MSG_TQ6: return "Load it into TQSL on the computer that made the request, then save a .p12.";
    case CERT_MSG_TQ5: return "In TQSL use Save Callsign Certificate to File to get the .p12.";
    default:           return "In TQSL use Save Callsign Certificate to File to get the .p12.";
    }
}

static void build_look(void)
{
    label(4, u.top + 2, &ui_font_semi_14, UI_AMBER, "NOT THE RIGHT FILE");
    label(LV_HOR_RES - 120, u.top + 4, &ui_font_semi_10, UI_DIM, "step 2 of 6");
    label(4, u.top + 30, &ui_font_semi_12, UI_FG, look_text(u.look_msg));
    label(4, u.top + 52, &ui_font_semi_10, UI_DIM, look_hint(u.look_msg));
    return_key(on_return);              /* back to where-from */
}

/* ---- step 3: the TQSL password (radio-only, masked) ---- */

static void on_pass(const char *text);

static void open_pass(void)
{
    ui_entry_open_secret("PASSWORD OF THE FILE", "", LOGSEND_PASS_MAX - 1, on_pass);
}

static void on_pass(const char *text)
{
    int i;

    for (i = 0; i < (int)sizeof u.load.file_pass - 1 && text[i]; i++)
        u.load.file_pass[i] = text[i];
    u.load.file_pass[i] = 0;
    if (logsend_read_fields(u.load.p12, u.load.p12_len, u.load.file_pass, "", &u.load.rec) == 0) {
        u.load.have_fields = 1;
        go(SC_CONFIRM);
    } else {
        memset(u.load.file_pass, 0, sizeof u.load.file_pass);
        kit_note("Wrong password, or the file is damaged. Try again.");
        go(SC_PASS);                    /* rebuild and re-open the keyboard */
    }
}

static void build_pass(void)
{
    label(4, u.top + 2, &ui_font_semi_14, UI_FG, "PASSWORD OF THE FILE");
    label(LV_HOR_RES - 120, u.top + 4, &ui_font_semi_10, UI_DIM, "step 3 of 6");
    label(4, u.top + 30, &ui_font_semi_12, UI_FG, "The password you typed in TQSL when you saved the .p12.");
    label(4, u.top + 52, &ui_font_semi_10, UI_DIM,
          "Typed on the radio only. The web keyboard and screen pictures are off.");
    /* the keyboard popup over the page */
    open_pass();
    return_key(on_return);
}

/* ---- step 4: is this your certificate? ---- */

static void date_or(char *out, int cap, struct cert_date d, const char *none)
{
    if (d.y)
        lv_snprintf(out, cap, "%04u-%02u-%02u", d.y, d.m, d.d);
    else
        lv_snprintf(out, cap, "%s", none);
}

static void on_confirm_yes(lv_event_t *e)
{
    (void)e;
    go(SC_LOCATION);
}

static void build_confirm(void)
{
    const struct cert_fields *c = &u.load.rec.f;
    struct cert_date today = { 0, 0, 0 };
    struct cert_fields loaded[CERT_SLOTS];
    char call[16], line[80], a[16], b[16];
    int n, flags, y = u.top + 24;

    station_call(call, sizeof call);
    read_list();                                        /* for the replace/duplicate check */
    n = loaded_fields(loaded);
    flags = cert_confirm_flags(c, today, call, loaded, n);

    label(4, u.top + 2, &ui_font_semi_14, UI_FG, "IS THIS YOUR CERTIFICATE?");
    label(292, u.top + 6, &ui_font_semi_10, UI_DIM, "step 4 of 6");  /* left of YES */

    lv_snprintf(line, sizeof line, "Call sign  %s   DXCC entity %ld", (const char *)c->call, (long)c->dxcc);
    label(4, y, &ui_font_semi_12, UI_FG, line); y += 18;
    date_or(a, sizeof a, c->qso_from, "--"); date_or(b, sizeof b, c->qso_to, "no end");
    lv_snprintf(line, sizeof line, "QSOs from  %s  to  %s", a, b);
    label(4, y, &ui_font_semi_12, UI_FG, line); y += 18;
    date_or(a, sizeof a, c->valid_from, "--"); date_or(b, sizeof b, c->valid_to, "--");
    lv_snprintf(line, sizeof line, "Valid      %s  to  %s", a, b);
    label(4, y, &ui_font_semi_12, UI_FG, line); y += 18;
    lv_snprintf(line, sizeof line, "Issued by  %s", c->issuer_is_arrl ? "ARRL Logbook of the World" : "not the ARRL (a test certificate)");
    label(4, y, &ui_font_semi_10, c->issuer_is_arrl ? UI_DIM : UI_AMBER, line); y += 16;

    /* the warnings (B5.5); EXPIRED blocks, the rest are notes */
    if (flags & CERT_W_EXPIRED)
        label(4, y, &ui_font_semi_10, UI_AMBER, "Expired: renew it in TQSL, then load the new .p12."), y += 14;
    if (flags & CERT_W_NOT_YET)
        label(4, y, &ui_font_semi_10, UI_AMBER, "Not valid yet (check the radio's date): nothing is signed until then."), y += 14;
    if (flags & CERT_W_NO_DATE)
        label(4, y, &ui_font_semi_10, UI_DIM, "The radio has no date yet: the dates are not checked."), y += 14;
    if (flags & CERT_W_OTHER_CALL) {
        lv_snprintf(line, sizeof line, "This is for %s, not your station call %s. Only %s contacts use it.",
                    (const char *)c->call, call[0] ? call : "(none)", (const char *)c->call);
        label(4, y, &ui_font_semi_10, UI_AMBER, line); y += 14;
    }
    if (flags & CERT_W_REPLACE)
        label(4, y, &ui_font_semi_10, UI_AMBER, "A certificate for this call is already loaded; this replaces it."), y += 14;

    if (!cert_confirm_blocked(flags))
        key(KEY_X, u.top + 2, KEY_W, KEY_H, "YES, MINE", on_confirm_yes);
    else
        label(KEY_X - 2, u.top + 10, &ui_font_semi_10, UI_AMBER, "cannot load");
    return_key(on_return);              /* CANCEL */
}

/* ---- step 5: station location (the profile name; grid/state on LOCATIONS) ---- */

static void on_loc_name(const char *text)
{
    int i;

    for (i = 0; i < (int)sizeof u.load.rec.profile - 1 && text[i]; i++)
        u.load.rec.profile[i] = text[i];
    u.load.rec.profile[i] = 0;
    rebuild();
}

static void on_loc_edit(lv_event_t *e)
{
    (void)e;
    ui_entry_open("LOCATION NAME", UI_ENTRY_CALL, u.load.rec.profile, (int)sizeof u.load.rec.profile - 1, on_loc_name);
    ui_entry_web_enter_ok();            /* a name sends nothing: the web keyboard may ENT it */
}

static void on_loc_save(lv_event_t *e)
{
    (void)e;
    if (!u.load.rec.profile[0])
        strcpy(u.load.rec.profile, "Home");
    go(SC_SEAL);
}

static void build_location(void)
{
    char line[80];

    label(4, u.top + 2, &ui_font_semi_14, UI_FG, "WHERE ARE YOU TRANSMITTING FROM?");
    /* no "step 5 of 6" here: the title fills the width and SAVE sits top-right */
    lv_snprintf(line, sizeof line, "Profile  %s", u.load.rec.profile[0] ? u.load.rec.profile : "Home");
    label(4, u.top + 30, &ui_font_semi_12, UI_FG, line);
    key(4, u.top + 50, 120, KEY_H, "NAME", on_loc_edit);
    label(4, u.top + 90, &ui_font_semi_10, UI_DIM,
          "The entity comes from the certificate. The grid, state and zones");
    label(4, u.top + 104, &ui_font_semi_10, UI_DIM,
          "are set per profile on the logbook's LOCATIONS page.");
    key(KEY_X, u.top + 2, KEY_W, KEY_H, "SAVE", on_loc_save);
    return_key(on_return);
}

/* ---- step 6: protect it (passphrase / PIN) and seal ---- */

static int seal_and_store(void)
{
    uint8_t der[2048];                  /* the public certificate DER (not secret) */
    int dn, slot;
    int n = logsend_seal(u.load.p12, u.load.p12_len, u.load.file_pass, u.load.seal_pass,
                         u.sealed, sizeof u.sealed);

    if (n == LOGSEND_SEAL_NORNG) {
        kit_note("This radio has no secure random source wired yet: not sealed.");
        return -1;
    }
    if (n < 0) {
        kit_note("Could not seal the key (the file or password).");
        return -1;
    }
    /* pull the public certificate DER out of the .p12 (the sender needs it
     * for the signed file's tCERT record, B4.2); the file password is still
     * in hand here. A failure or an over-large DER just means LoTW cannot be
     * sent for this certificate; the certificate still loads. */
    dn = sbx_tq8_p12_cert_der(u.load.p12, (int)u.load.p12_len,
                              (const uint8_t *)u.load.file_pass,
                              (int)strlen(u.load.file_pass), der, (int)sizeof der);
    slot = cert_store_add(&u.io, &u.load.rec, dn > 0 ? der : 0,
                          dn > 0 ? (uint32_t)dn : 0, u.sealed, (uint32_t)n);
    memset(u.sealed, 0, sizeof u.sealed);
    memset(der, 0, sizeof der);
    if (slot == CERT_ADD_FULL) {
        kit_note("All 8 slots are full: remove one first.");
        return -1;
    }
    if (slot < 0) {
        kit_note("Could not save it to the card.");
        return -1;
    }
    return 0;
}

static void finish_seal(void)
{
    if (seal_and_store() != 0) {
        /* the fields and the file are kept so the operator can try again */
        memset(u.seal_first, 0, sizeof u.seal_first);
        memset(u.load.seal_pass, 0, sizeof u.load.seal_pass);
        return;
    }
    /* the DONE screen reads the public fields (u.load.rec, kept); both
     * passphrases are wiped now that the key is sealed and stored (B5.7) */
    logsend_load_wipe_secrets(&u.load);
    memset(u.seal_first, 0, sizeof u.seal_first);
    go(SC_DONE);
}

static void on_seal_phrase2(const char *text);
static void on_seal_phrase1(const char *text)
{
    int i;

    if ((int)strlen(text) < 12) {
        kit_note("Use 12 characters or more (four or five plain words).");
        return;                         /* the keyboard is gone; the SAVE key re-opens it */
    }
    for (i = 0; i < (int)sizeof u.seal_first - 1 && text[i]; i++)
        u.seal_first[i] = text[i];
    u.seal_first[i] = 0;
    ui_entry_open_secret("TYPE IT AGAIN", "", LOGSEND_PASS_MAX - 1, on_seal_phrase2);
}

static void on_seal_phrase2(const char *text)
{
    int i;

    if (strcmp(text, u.seal_first) != 0) {
        memset(u.seal_first, 0, sizeof u.seal_first);
        kit_note("The two did not match. Start the passphrase again.");
        return;
    }
    for (i = 0; i < (int)sizeof u.load.seal_pass - 1 && text[i]; i++)
        u.load.seal_pass[i] = text[i];
    u.load.seal_pass[i] = 0;
    memset(u.seal_first, 0, sizeof u.seal_first);
    finish_seal();
}

static void on_seal_pin(const char *text)
{
    int i;

    if ((int)strlen(text) < 6) {
        kit_note("Use 6 digits or more.");
        return;
    }
    for (i = 0; i < (int)sizeof u.load.seal_pass - 1 && text[i]; i++)
        u.load.seal_pass[i] = text[i];
    u.load.seal_pass[i] = 0;
    finish_seal();
}

static void on_seal_passphrase(lv_event_t *e)
{
    (void)e;
    u.seal_method = LS_SEAL_PASSPHRASE;
    ui_entry_open_secret("NEW PASSPHRASE", "", LOGSEND_PASS_MAX - 1, on_seal_phrase1);
}

static void on_seal_pin_key(lv_event_t *e)
{
    (void)e;
    if (!u.pin_warned) {
        u.pin_warned = 1;
        kit_note("A PIN does NOT protect the card if it is lost. Tap PIN again to accept.");
        return;
    }
    u.seal_method = LS_SEAL_PIN;
    ui_entry_open("NEW PIN", UI_ENTRY_DIGITS, "", 12, on_seal_pin);
}

static void on_seal_same(lv_event_t *e)
{
    (void)e;
    if ((int)strlen(u.load.file_pass) < 12) {
        kit_note("The file's password is shorter than 12: choose PASSPHRASE.");
        return;
    }
    u.seal_method = LS_SEAL_SAME;
    strcpy(u.load.seal_pass, u.load.file_pass);
    finish_seal();
}

static void build_seal(void)
{
    label(4, u.top + 2, &ui_font_semi_14, UI_FG, "PROTECT IT ON THIS CARD");
    label(LV_HOR_RES - 120, u.top + 4, &ui_font_semi_10, UI_DIM, "step 6 of 6");
    key(4, u.top + 26, 160, KEY_H, "PASSPHRASE", on_seal_passphrase);
    label(170, u.top + 32, &ui_font_semi_10, UI_DIM, "12+ characters. Safe if the card is lost.");
    key(4, u.top + 26 + KEY_H + KEY_GAP, 160, KEY_H, u.pin_warned ? "PIN (accept?)" : "PIN", on_seal_pin_key);
    label(170, u.top + 32 + KEY_H + KEY_GAP, &ui_font_semi_10, UI_AMBER, "6+ digits. NOT safe if the card is lost.");
    key(4, u.top + 26 + 2 * (KEY_H + KEY_GAP), 220, KEY_H, "SAME AS THE FILE", on_seal_same);
    label(4, u.top + 26 + 3 * (KEY_H + KEY_GAP) + 2, &ui_font_semi_10, UI_DIM,
          "Asked when you send to the ARRL logbook. Nothing recovers a lost passphrase.");
    if (!logsend_have_random())
        label(4, UI_PAGE_RETURN_Y - 16, &ui_font_semi_10, UI_AMBER,
              "No secure random source on this radio yet: sealing is not available.");
    return_key(on_return);
}

/* ---- DONE ---- */

static void on_done_delete(lv_event_t *e)
{
    uint32_t cl, sz;

    (void)e;
    /* overwrite the .p12 with zeros, then delete it (B5.4 step 6) */
    if (u.load.from_card && u.load.card_name[0]) {
        /* it was loaded from one of the scanned dirs; find it again to wipe */
        uint32_t dir = u.files[0].dir;  /* best effort: use its remembered dir if any */
        int i;
        dir = 0;
        for (i = 0; i < u.n_files; i++)
            if (!strcmp(u.files[i].name, u.load.card_name))
                dir = u.files[i].dir;
        if (fat_find_in(dir, u.load.card_name, 0, &cl, &sz) == 0) {
            if (sz <= sizeof u.sealed) {
                memset(u.sealed, 0, sz);
                fat_done(fat_write(dir, u.load.card_name, u.sealed, sz, 0x5D97, 0));
                memset(u.sealed, 0, sizeof u.sealed);
            }
            fat_done(fat_delete(dir, u.load.card_name));
        }
    }
    kit_note("The .p12 was removed from the card.");
    wipe_flow();
    go(SC_LIST);
}

static void on_done_keep(lv_event_t *e)
{
    (void)e;
    wipe_flow();
    go(SC_LIST);
}

static void build_done(void)
{
    char line[80];

    label(4, u.top + 2, &ui_font_semi_14, UI_FG, "DONE");
    lv_snprintf(line, sizeof line, "Certificate for %s is ready.", (const char *)u.load.rec.f.call);
    label(4, u.top + 28, &ui_font_semi_12, UI_FG, line);
    if (u.load.rec.f.valid_to.y) {
        lv_snprintf(line, sizeof line, "Valid to %04u-%02u-%02u. Location: %s.",
                    u.load.rec.f.valid_to.y, u.load.rec.f.valid_to.m, u.load.rec.f.valid_to.d,
                    u.load.rec.profile[0] ? u.load.rec.profile : "Home");
        label(4, u.top + 46, &ui_font_semi_10, UI_DIM, line);
    }
    label(4, u.top + 66, &ui_font_semi_10, UI_DIM, "Locked: the passphrase is asked when you send.");
    if (u.load.from_card && u.load.card_name[0]) {
        label(4, u.top + 90, &ui_font_semi_10, UI_FG, "Delete the .p12 from the card? The radio keeps its own sealed copy.");
        key(4, u.top + 108, 180, KEY_H, "DELETE (recommended)", on_done_delete);
        key(190, u.top + 108, 90, KEY_H, "KEEP", on_done_keep);
    } else {
        key(4, u.top + 96, 90, KEY_H, "OK", on_done_keep);
    }
    return_key(on_done_keep);
}

/* ======== the SEND side (docs/LOGGING_DESIGN.md C3) ======== */

/* the service names on the rows (brand names, the same in every language) */
static const char *svc_name(int svc)
{
    switch (svc) {
    case LSVC_LOTW:    return "LoTW";
    case LSVC_QRZ:     return "QRZ";
    case LSVC_EQSL:    return "eQSL";
    case LSVC_CLUBLOG: return "Club Log";
    case LSVC_HAMQTH:  return "HamQTH";
    case LSVC_WAVELOG: return "Wavelog";
    default:           return "?";
    }
}

/* a held contact's reason (LSH_*) as its screen text */
static const char *hold_text(int reason)
{
    switch (reason) {
    case LSH_TIME_UNCHECKED: return tr(STR_LOGSEND_H_TIME);
    case LSH_NO_CERT:        return tr(STR_LOGSEND_H_NOCERT);
    case LSH_RPT:            return tr(STR_LOGSEND_H_RPT);
    case LSH_INTERNET:       return tr(STR_LOGSEND_H_NET);
    case LSH_ECHO:           return tr(STR_LOGSEND_H_ECHO);
    case LSH_IRLP:           return tr(STR_LOGSEND_H_IRLP);
    case LSH_BAD_ADIF:       return tr(STR_LOGSEND_H_BADADIF);
    default:                 return "";
    }
}

/* build the queue cfg from the saved switches and the live facts */
static void build_queue_cfg(struct ls_queue_cfg *q)
{
    ls_cfg_to_queue(&u.cfg, u.net_checked, u.have_login, u.clublog_key_missing, q);
}

/* a service's one-word status on its row: OFF / the gate's reason / ready /
 * stopped. Uses a representative direct, timed, certificate-backed contact
 * so the row shows the service-wide gate, not a per-contact hold. */
static const char *svc_status(int svc, const struct ls_queue_cfg *q)
{
    struct ls_contact direct = { LS_PATH_DIRECT, 1, 1, 1 };
    int why = LSH_NONE;

    if (logsend_svc_stopped(u.sta, u.sta_len, svc))
        return tr(STR_LOGSEND_ST_STOPPED);
    if (logsend_decide(&direct, svc, q, &why))
        return tr(STR_LOGSEND_READY);
    switch (why) {
    case LSH_MASTER_OFF: return tr(STR_LOGSEND_ST_MASTER_OFF);
    case LSH_SVC_OFF:    return tr(STR_LOGSEND_ST_OFF);
    case LSH_NO_TLS:     return tr(STR_LOGSEND_ST_NO_TLS);
    case LSH_NO_LOGIN:   return tr(STR_LOGSEND_ST_NO_LOGIN);
    case LSH_NO_KEY:     return tr(STR_LOGSEND_ST_NO_KEY);
    default:             return "";
    }
}

/* ---- the card files: LOGSEND.CFG (the switches) and LOG.STA (the queue) ---- */

#define LS_DATE 0x5D97                  /* a file date without a clock (as cert_store_card) */

static int ls_config_dir(int make, uint32_t *dir)
{
    uint32_t cfg;
    int r;
    if (make) {
        if ((r = sdp_write_dir(SDP_CONFIG, LS_DATE, 0, &cfg)))
            return r;
        *dir = cfg;
        return 0;
    }
    if ((r = sdp_new_dir(SDP_CONFIG, &cfg)) && (r = sdp_old_dir(SDP_CONFIG, &cfg)))
        return r;
    *dir = cfg;
    return 0;
}

static void cfg_load(void)
{
    uint32_t dir, cl, size;
    uint8_t raw[64];

    ls_cfg_default(&u.cfg);             /* everything off until proven otherwise */
    if (ls_config_dir(0, &dir))
        return;
    if (fat_find_in(dir, "LOGSEND.CFG", 0, &cl, &size))
        return;
    if (size > sizeof raw)
        size = sizeof raw;
    if (fat_load(cl, size, raw, sizeof raw))
        return;
    ls_cfg_parse(raw, size, &u.cfg);    /* a damaged file -> stays at the defaults */
}

static void cfg_save(void)
{
    uint32_t dir;
    uint8_t raw[64];
    int n = ls_cfg_write(&u.cfg, raw, sizeof raw);
    if (n <= 0)
        return;
    if (ls_config_dir(1, &dir))
        return;                         /* no card: the switch stays in RAM only */
    fat_done(fat_write(dir, "LOGSEND.CFG", raw, (uint32_t)n, LS_DATE, 0));
}

static void sta_load(void)
{
    uint32_t dir, cl, size;

    u.sta_len = 0;
    if (ls_config_dir(0, &dir))
        return;
    if (fat_find_in(dir, "LOG.STA", 0, &cl, &size))
        return;
    if (size > sizeof u.sta)
        size = sizeof u.sta;            /* a window: the newest records matter most */
    if (fat_load(cl, size, u.sta, sizeof u.sta) == 0)
        u.sta_len = size;
}

/* ---- the first-time page (C3: say what is sent and to whom) ---- */

static void para(int x, int y, int w, const lv_font_t *f, uint32_t c, const char *t)
{
    lv_obj_t *l = ui_text(u.root, f, c, t);
    lv_obj_set_pos(l, x, y);
    lv_obj_set_width(l, w);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
}

static void on_gotit(lv_event_t *e)
{
    (void)e;
    u.cfg.seen_first = 1;
    cfg_save();
    go(SC_SEND);
}

static void build_send_first(void)
{
    int w = LV_HOR_RES - 12, y = u.top + 34; /* below the title and the GOT IT key */

    label(4, u.top + 2, &ui_font_semi_14, UI_FG, tr(STR_LOGSEND_FIRST_TITLE));
    para(4, y, w, &ui_font_semi_12, UI_FG, tr(STR_LOGSEND_FIRST_1));
    y += 20;
    para(4, y, w, &ui_font_semi_10, UI_DIM, tr(STR_LOGSEND_FIRST_2));
    y += 42;
    para(4, y, w, &ui_font_semi_10, UI_AMBER, tr(STR_LOGSEND_FIRST_3));
    y += 36;
    para(4, y, w, &ui_font_semi_10, UI_FG, tr(STR_LOGSEND_FIRST_4));

    key(KEY_X, u.top + 2, KEY_W, KEY_H, tr(STR_LOGSEND_GOTIT), on_gotit);
    return_key(on_return);
}

/* ---- the SEND page: master + per-service switches, counts ---- */

static void on_master(lv_event_t *e)
{
    (void)e;
    u.cfg.master = !u.cfg.master;
    cfg_save();
    rebuild();
}

static void on_svc(lv_event_t *e)
{
    int svc = (int)(intptr_t)lv_event_get_user_data(e);
    if (svc >= 0 && svc < LSVC_N) {
        u.cfg.on[svc] = !u.cfg.on[svc];
        cfg_save();
        rebuild();
    }
}

static void on_send_do(lv_event_t *e)
{
    (void)e;
    /* The actual send loop runs on the radio over the kit's checked-TLS
     * socket (ls_send_one / sbx_tq8_* ); with no Wi-Fi there is nothing to
     * do here but say so. Nothing keys or tunes. */
    if (!u.net_checked)
        kit_note(tr(STR_LOGSEND_NEED_WIFI));
    else
        kit_note(tr(STR_LOGSEND_SENDING));
}

static void on_view(lv_event_t *e)
{
    (void)e;
    go(SC_SEND_LIST);
}

/* one switch row: the name, its ON/OFF, and a short status */
static void switch_row(int y, const char *name, int on, const char *status,
                       lv_event_cb_t cb, int user)
{
    lv_obj_t *row = ui_box(u.root, 2, y, LV_HOR_RES - 100, 18);
    lv_obj_t *l;

    ui_tile_style(row, UI_TILE_NORMAL);
    lv_obj_add_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(row, cb, LV_EVENT_CLICKED, (void *)(intptr_t)user);
    l = ui_text(row, &ui_font_semi_12, UI_FG, name);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 4, 0);
    l = ui_text(row, &ui_font_semi_12, on ? UI_FG : UI_DIM,
                on ? tr(STR_LOGSEND_ON) : tr(STR_LOGSEND_OFF));
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 96, 0);
    l = ui_text(row, &ui_font_semi_10, UI_DIM, status);
    lv_obj_align(l, LV_ALIGN_LEFT_MID, 140, 0);
}

static void build_send(void)
{
    struct ls_queue_cfg q;
    int y, i, nc[LSQ_HELD + 1];
    char line[80];

    if (!u.cfg.seen_first) {            /* the first time: explain, then come back */
        go(SC_SEND_FIRST);
        return;
    }

    label(4, u.top + 2, &ui_font_semi_14, UI_FG, tr(STR_LOGSEND_SEND_TITLE));

    build_queue_cfg(&q);

    y = u.top + 22;
    switch_row(y, tr(STR_LOGSEND_MASTER), u.cfg.master, "", on_master, -1);
    y += 20;
    for (i = 0; i < LSVC_N; i++) {
        switch_row(y, svc_name(i), u.cfg.on[i], svc_status(i, &q), on_svc, i);
        y += 18;
    }

    logsend_sta_tally(u.sta, u.sta_len, -1, nc);
    lv_snprintf(line, sizeof line, tr(STR_LOGSEND_COUNTS),
                nc[LSQ_WAITING], nc[LSQ_SENT], nc[LSQ_DONE],
                nc[LSQ_REFUSED], nc[LSQ_HELD]);
    label(4, y + 4, &ui_font_semi_10, UI_DIM, line);

    key(KEY_X, u.top + 2, KEY_W, KEY_H, tr(STR_LOGSEND_SEND_KEY), on_send_do);
    key(KEY_X, u.top + 2 + KEY_H + KEY_GAP, KEY_W, KEY_H, tr(STR_LOGSEND_VIEW_KEY), on_view);
    return_key(on_return);
}

/* ---- WHAT IS WAITING: each contact's state and, if held, the reason ---- */

/* read one unsigned from [*p, end), skipping leading spaces; 1 ok, 0 none */
static int line_u(const char **p, const char *end, uint32_t *v)
{
    const char *s = *p;
    while (s < end && *s == ' ')
        s++;
    if (s >= end || *s < '0' || *s > '9')
        return 0;
    uint32_t n = 0;
    while (s < end && *s >= '0' && *s <= '9')
        n = n * 10u + (uint32_t)(*s++ - '0');
    *v = n;
    *p = s;
    return 1;
}

static void build_send_list(void)
{
    int nc[LSQ_HELD + 1], y, shown = 0;
    char line[80];
    struct { uint32_t id; uint16_t rev; uint8_t svc; } seen[16];
    int nseen = 0;

    label(4, u.top + 2, &ui_font_semi_14, UI_FG, tr(STR_LOGSEND_LIST_TITLE));
    logsend_sta_tally(u.sta, u.sta_len, -1, nc);
    lv_snprintf(line, sizeof line, tr(STR_LOGSEND_COUNTS),
                nc[LSQ_WAITING], nc[LSQ_SENT], nc[LSQ_DONE],
                nc[LSQ_REFUSED], nc[LSQ_HELD]);
    label(4, u.top + 22, &ui_font_semi_12, UI_FG, line);

    /* list each held or refused contact once, by its latest state */
    y = u.top + 44;
    {
        const char *p = (const char *)u.sta, *end = p + u.sta_len;
        while (p < end && shown < 9) {
            const char *nl = p;
            while (nl < end && *nl != '\n')
                nl++;
            if (nl >= end)
                break;
            const char *q2 = p;
            uint32_t id, rev, sv, st;
            p = nl + 1;
            if (!line_u(&q2, nl, &id) || !line_u(&q2, nl, &rev) ||
                !line_u(&q2, nl, &sv) || !line_u(&q2, nl, &st))
                continue;
            if (sv >= LSVC_N)
                continue;

            /* already shown this contact? */
            int dup = 0, k;
            for (k = 0; k < nseen; k++)
                if (seen[k].id == id && seen[k].rev == rev && seen[k].svc == (uint8_t)sv)
                    dup = 1;
            if (dup)
                continue;

            struct ls_sta_rec r;
            char msg[48];
            if (!logsend_sta_latest(u.sta, u.sta_len, id, (uint16_t)rev, (int)sv,
                                    &r, msg, sizeof msg))
                continue;
            if (nseen < (int)(sizeof seen / sizeof seen[0])) {
                seen[nseen].id = id;
                seen[nseen].rev = (uint16_t)rev;
                seen[nseen].svc = (uint8_t)sv;
                nseen++;
            }
            if (r.state != LSQ_HELD && r.state != LSQ_REFUSED)
                continue;

            /* a held reason is an LSH_* number we wrote; a refusal carries
             * the service's own words */
            const char *why = msg;
            if (r.state == LSQ_HELD) {
                const char *mp = msg;
                uint32_t code = 0;
                if (line_u(&mp, msg + sizeof msg, &code))
                    why = hold_text((int)code);
            }
            lv_snprintf(line, sizeof line, "%s %s  %s",
                        r.state == LSQ_HELD ? tr(STR_LOGSEND_L_HELD) : tr(STR_LOGSEND_L_NO),
                        svc_name((int)sv), why);
            label(4, y, &ui_font_semi_10, r.state == LSQ_HELD ? UI_DIM : UI_AMBER, line);
            y += 15;
            shown++;
        }
    }
    if (shown == 0 && nc[LSQ_WAITING] == 0 && nc[LSQ_SENT] == 0)
        label(4, y, &ui_font_semi_12, UI_DIM, tr(STR_LOGSEND_NOTHING));
    return_key(on_return);
}

/* ---- the screen switch ---- */

static void rebuild(void)
{
    lv_obj_clean(u.root);
    u.web_secs = 0;
    switch (u.sc) {
    case SC_LIST:     build_list();     break;
    case SC_DETAIL:   build_detail();   break;
    case SC_LOAD:     build_load();     break;
    case SC_WEB:      build_web();      break;
    case SC_HELP:     build_help();     break;
    case SC_CARD:     build_card();     break;
    case SC_LOOK:     build_look();     break;
    case SC_PASS:     build_pass();     break;
    case SC_CONFIRM:  build_confirm();  break;
    case SC_LOCATION: build_location(); break;
    case SC_SEAL:     build_seal();     break;
    case SC_DONE:     build_done();     break;
    case SC_SEND:       build_send();       break;
    case SC_SEND_FIRST: build_send_first(); break;
    case SC_SEND_LIST:  build_send_list();  break;
    default:          build_list();     break;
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

/* The platform's secure random source for the seal (B5.4 step 6). Weak, so
 * a radio build that has not wired one links to 0 and sealing refuses rather
 * than use weak randomness; the simulator defines it (sim/fake_tq8.c). On the
 * radio it is wired to the NWP's true RNG (a kit service; see
 * docs/cloud/b4-log-cert.md). */
extern int logsend_platform_random(uint8_t *out, int n) __attribute__((weak));

void logsend_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    memset(&u, 0, sizeof u);
    u.root = root;
    u.top = top;
    u.exit = exit;
    cert_store_card_io(&u.io);
    cert_recv_init(&u.recv);
    logsend_set_random(logsend_platform_random ? logsend_platform_random : 0);
    u.built = 1;
    go(SC_LIST);
}

void logsend_ui_update(void)
{
    if (!u.built)
        return;
    if (u.sc == SC_WEB) {
        uint32_t secs;
        const uint8_t *p;
        uint32_t plen;
        char line[48];

        cert_recv_tick(&u.recv, now_ms());      /* shut the window if it timed out */
        /* a file arrived on the /cert page: copy it into the load buffer and
         * join the card path at LOOK (B5.4: "The web upload joins it at LOOK") */
        if (cert_recv_held(&u.recv, &p, &plen) && plen && plen <= LOGSEND_P12_MAX) {
            memcpy(u.load.p12, p, plen);
            u.load.p12_len = plen;
            u.load.from_card = 0;               /* from the web: never on the card */
            u.load.card_name[0] = 0;
            cert_recv_wipe(&u.recv);            /* out of the receive buffer at once */
            look_file();
            return;
        }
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
    wipe_flow();                        /* every secret gone when the app leaves (B5.7) */
    u.built = 0;
}

int logsend_ui_back(void)
{
    int to;

    if (u.sc == SC_LIST)
        return 0;                       /* EXIT leaves the app */
    to = back_to(u.sc);                 /* wipes the flow's secrets where needed */
    go(to < 0 ? SC_LIST : to);
    return 1;
}

#if SIM
void logsend_ui_demo(int kind)
{
    static const char good[] = "SBXFAKEP12 made-up certificate, sim only";
    static const char tq6[]  = "SBXTQ6 the ARRL reply, sim only";

    if (!u.built)
        return;
    ui_popup_close_all();               /* dismiss a keyboard left open by a previous demo */
    wipe_flow();

    /* the SEND screens: inject made-up switches and a made-up LOG.STA so the
     * page can be shot without a card or Wi-Fi (sim only, never a radio) */
    if (kind == 10 || kind == 11 || kind == 12) {
        struct ls_sta_rec r;
        char m[8];
        ls_cfg_default(&u.cfg);
        u.net_checked = 0;              /* no Wi-Fi in the sim */
        u.clublog_key_missing = 1;
        memset(u.have_login, 0, sizeof u.have_login);
        if (kind == 10) {               /* the first-time page */
            u.cfg.seen_first = 0;
            go(SC_SEND);                /* redirects to SC_SEND_FIRST */
            return;
        }
        /* kinds 11 and 12: the switches are set up, with a sample queue */
        u.cfg.seen_first = 1;
        u.cfg.master = 1;
        u.cfg.on[LSVC_LOTW] = 1;
        u.cfg.lotw_unchecked = 1;       /* owner allowed LoTW on the unchecked link */
        u.cfg.on[LSVC_QRZ] = 1;
        u.have_login[LSVC_QRZ] = 1;     /* QRZ has a login but no checked link */
        u.cfg.on[LSVC_EQSL] = 1;        /* eQSL on but no login -> set up the login */
        u.sta_len = 0;
        r = (struct ls_sta_rec){ 1, 1, LSVC_LOTW, LSQ_DONE };
        logsend_sta_append(u.sta, sizeof u.sta, &u.sta_len, &r, "");
        r = (struct ls_sta_rec){ 2, 1, LSVC_LOTW, LSQ_HELD };
        format(m, sizeof m, "%d", LSH_NO_CERT);
        logsend_sta_append(u.sta, sizeof u.sta, &u.sta_len, &r, m);
        r = (struct ls_sta_rec){ 3, 1, LSVC_LOTW, LSQ_HELD };
        format(m, sizeof m, "%d", LSH_RPT);
        logsend_sta_append(u.sta, sizeof u.sta, &u.sta_len, &r, m);
        r = (struct ls_sta_rec){ 4, 1, LSVC_QRZ, LSQ_REFUSED };
        logsend_sta_append(u.sta, sizeof u.sta, &u.sta_len, &r, "duplicate QSO");
        r = (struct ls_sta_rec){ 5, 1, LSVC_QRZ, LSQ_SENT };
        logsend_sta_append(u.sta, sizeof u.sta, &u.sta_len, &r, "");
        go(kind == 12 ? SC_SEND_LIST : SC_SEND);
        return;
    }

    if (kind == 3) { go(SC_LOAD); return; }     /* where from (step 1) */
    if (kind == 6) { go(SC_HELP); return; }     /* the TQSL steps (B5.2) */
    if (kind == 7) { go(SC_WEB);  return; }     /* WAITING FOR THE FILE */
    if (kind == 8) { go(SC_CARD); return; }     /* ON THE CARD (the finder) */
    if (kind == 1) {
        memcpy(u.load.p12, tq6, sizeof tq6);
        u.load.p12_len = sizeof tq6 - 1;
        u.load.from_card = 0;
        look_file();                    /* the wrong-file screen */
        return;
    }
    memcpy(u.load.p12, good, sizeof good);
    u.load.p12_len = sizeof good - 1;
    if (kind == 2) {
        u.load.from_card = 1;           /* a card file (its name is set by the real finder) */
        look_file();                    /* -> the password keyboard (step 3) */
        return;
    }
    u.load.from_card = 0;
    strcpy(u.load.file_pass, "test1234");
    if (logsend_read_fields(u.load.p12, u.load.p12_len, u.load.file_pass, "", &u.load.rec) != 0)
        return;
    u.load.have_fields = 1;
    if (kind == 4) {                    /* step 5: the station location */
        go(SC_LOCATION);
    } else if (kind == 5) {             /* step 6: protect it */
        strcpy(u.load.rec.profile, "Home");
        go(SC_SEAL);
    } else {
        go(SC_CONFIRM);                 /* step 4 */
    }
}
#endif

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

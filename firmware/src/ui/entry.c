/* The entry popup (entry.h): keys in the tiles' style, the text so far at
 * the top right, amber, with a '_' where the next character goes. */
#include "FreeRTOS.h"
#include "task.h"
#include "entry.h"
#include "lib.h"
#include "popup.h"
#include "theme.h"
#include "lang.h"

#define X 6
#define Y 26
#define W 468
#define H 244
#define KW 40                           /* a key */
#define KH 34
#define GX 45                           /* key to key */
#define GY 40
#define TOP 36                          /* the first row */
#define LEFT 12                         /* the first column: ten keys, about centred */
#define FIELD_X 170                     /* the field's left edge, when the title leaves room */
#define FIELD_MIN_W 80                  /* its least width: UI_ENTRY_MAX's end and the '_' in sight */
#define TITLE_X 12                      /* popup.c's title, its left edge in the card */
_Static_assert(LEFT + 9 * GX + KW <= W - 10, "the keys inside the card");

#define LINE_SEEN 27                    /* a line's characters in sight: the last ones */

static char text[UI_ENTRY_LINE_MAX + 1];
static int len, max_len;
static void (*done_cb)(const char *);
static void (*watch_cb)(const char *, char *, int, uint32_t *);
static lv_obj_t *field, *title_lbl, *offer;
static char title_text[40];
static int opened;                      /* popups so far */
static int popup;                       /* the one all this is of (ui_popup_id) */
static uint8_t is_open, kind_now, web_enter_ok;     /* for the web keyboard (ui_entry_web_*) */
static volatile uint8_t secret;         /* a radio-only passphrase: masked, never mirrored */
static volatile uint8_t was_secret_;    /* one was open, and closed at @secret_at */
static volatile TickType_t secret_at;
#define DRAWN_MS 300                    /* closed: what was under it is drawn again within this */
static uint8_t ent_closing;             /* ENT is closing the popup: its @done still needs the text */

/* Zero the typed text (and the one '_'-slot byte past it) so a radio-only
 * passphrase (B5.7) never lingers in this module's static buffer. Safe for a
 * plain entry too. */
static void wipe_text(void)
{
    memset(text, 0, sizeof text);
    len = 0;
}

static void show(void)
{
    char b[UI_ENTRY_LINE_MAX + 2];
    int i, from = kind_now == UI_ENTRY_LINE && len > LINE_SEEN - 1 ? len - (LINE_SEEN - 1) : 0;

    for (i = 0; i < len - from && i < UI_ENTRY_LINE_MAX; i++)
        b[i] = secret ? '*' : text[from + i];   /* a passphrase is shown masked */
    if (len < max_len)
        b[i++] = '_';
    b[i] = 0;
    lv_label_set_text(field, b);
    if (watch_cb && title_lbl) {
        char note[40];
        uint32_t colour = 0;

        note[0] = 0;
        text[len] = 0;
        watch_cb(text, note, sizeof note, &colour);
        lv_label_set_text(title_lbl, note[0] ? note : title_text);
        lv_obj_set_style_text_color(title_lbl, ui_c(note[0] && colour ? colour : UI_CYAN), 0);
    }
}

static void closed(void)
{
    if (ui_popup_has(popup))
        return;                         /* an older one, shut under it (ui_popup_close_id) */
    /* On ENT, press() keeps the text for its @done callback and wipes it
     * itself right after; on every OTHER way out -- the return key, a touch
     * outside, EXIT (radio_ui.c), a popup replaced under it -- a radio-only
     * passphrase is wiped from RAM here and now (B5.7). */
    if (secret && !ent_closing)
        wipe_text();
    if (secret) {
        secret_at = xTaskGetTickCount();
        was_secret_ = 1;
    }
    secret = 0;
    is_open = web_enter_ok = 0;         /* the web-ENT mark is cleared at every close */
    done_cb = 0;
    watch_cb = 0;
    title_lbl = 0;
    offer = 0;
}

void ui_entry_watch(void (*watch)(const char *text, char *note, int size, uint32_t *colour))
{
    if (!field || !title_lbl)
        return;
    watch_cb = watch;
    show();
}

void ui_entry_offer(const char *who)
{
    int w;

    if (!is_open || !offer)
        return;
    lv_obj_update_layout(field);
    w = lv_obj_get_width(lv_obj_get_parent(offer)) - lv_obj_get_width(field) - 28;
    lv_obj_set_width(offer, w > 20 ? w : 20);
    lv_label_set_text(offer, w > 20 ? who : "");
}

int ui_entry_private(void)
{
    return secret || (was_secret_ && xTaskGetTickCount() - secret_at < pdMS_TO_TICKS(DRAWN_MS));
}

int ui_entry_now(void)
{
    return is_open ? opened : 0;
}

/* a key: a character, '\b' DEL, '\n' ENT */
static void press(int k)
{
    if (k == '\n') {                    /* ENT: the text, and closed */
        void (*cb)(const char *) = done_cb;
        int was_secret = secret;

        text[len] = 0;
        ent_closing = 1;                /* closed() leaves the text for @cb */
        ui_popup_close();               /* done_cb cleared by closed() */
        ent_closing = 0;
        if (cb)
            cb(text);
        /* the passphrase is wiped once @cb has copied/sealed it (B5.7); an
         * entry @cb opened has the text for itself, and wiped the rest */
        if (was_secret && !is_open)
            wipe_text();
        return;
    }
    if (k == '\b') {
        if (len)
            len--;
    } else if (len < max_len) {
        text[len++] = (char)k;
    }
    show();
}

static void on_key(lv_event_t *e)
{
    press((int)(intptr_t)lv_event_get_user_data(e));
}

/* A secret (passphrase) popup is radio-only: the web keyboard sees no popup
 * at all, so its title and text never leave the radio and no web key reaches
 * it (entry.h, docs/LOGGING_DESIGN.md B5.7). */
int ui_entry_web_open(void)
{
    return is_open && !secret;
}

void ui_entry_web_enter_ok(void)
{
    web_enter_ok = is_open;
}

int ui_entry_web_enter_is_ok(void)
{
    return is_open && web_enter_ok && !secret;
}

const char *ui_entry_web_title(void)
{
    return (is_open && !secret) ? title_text : "";
}

const char *ui_entry_web_text(void)
{
    if (!is_open || secret)
        return "";
    text[len] = 0;
    return text;
}

int ui_entry_web_key(int k)
{
    if (!is_open || secret)
        return 0;
    if (k == 0x1B) {                    /* the return key's: closed without */
        ui_popup_close();
        return 1;
    }
    if (k == '\n' && !web_enter_ok)
        return 0;                       /* this popup's ENT is the operator's own */
    if (k >= 'a' && k <= 'z' && kind_now == UI_ENTRY_CALL)
        k -= 32;                        /* the keys show capitals */
    if (k != '\b' && k != '\n' && !(kind_now == UI_ENTRY_LINE && k >= ' ' && k <= '~') &&
        !((k >= '0' && k <= '9') ||
          (kind_now == UI_ENTRY_CALL && ((k >= 'A' && k <= 'Z') || k == '/' || k == '-' || k == ' '))))
        return 0;                       /* not one of its keys */
    press(k);
    return 1;
}

/* a key at x, y (in keys), @w keys wide, @label on it, @k what it types */
static void key(lv_obj_t *card, int x, int y, int w, int h, const char *label, int k, bool hi)
{
    lv_obj_t *t = ui_box(card, x, y, w, h), *l;

    lv_obj_add_flag(t, LV_OBJ_FLAG_CLICKABLE);
    ui_tile_style(t, hi ? UI_TILE_CYAN : UI_TILE_NORMAL);
    lv_obj_add_event_cb(t, on_key, LV_EVENT_CLICKED, (void *)(intptr_t)k);
    l = ui_text(t, &ui_font_bold_16, UI_FG, label);
    lv_obj_align(l, LV_ALIGN_CENTER, 0, 0);
}

static void open_core(const char *title, enum ui_entry_kind kind, const char *initial, int max,
                      void (*done)(const char *text), int is_secret)
{
    static const char *const rows[4] = { "1234567890", "QWERTYUIOP", "ASDFGHJKL/", "ZXCVBNM-" };
    lv_obj_t *card, *box;
    char b[2] = { 0, 0 };

    max_len = kind == UI_ENTRY_LINE ? UI_ENTRY_LINE_MAX : UI_ENTRY_MAX;
    if (max < max_len)
        max_len = max;
    secret = 0;                         /* an entry shut by this push must not wipe @initial */
    card = ui_popup_push(X, Y, W, H, title, closed);
    popup = ui_popup_id();
    secret = is_secret ? 1 : 0;         /* after the push: closed() clears it */
    for (len = 0; initial && initial[len] && len < max_len; len++)
        text[len] = initial[len];       /* @initial may be @text itself */
    memset(text + len, 0, sizeof text - (unsigned)len);     /* nothing of an older one stays */
    is_open = 1;
    opened = opened < 0x7FFFFFFF ? opened + 1 : 1;
    kind_now = (uint8_t)kind;
    web_enter_ok = 0;                   /* until the opener says its ENT sends nothing */
    done_cb = done;
    watch_cb = 0;
    title_lbl = lv_obj_get_child(card, 0);  /* the title: popup.c makes it first */
    lv_snprintf(title_text, sizeof title_text, "%s", title ? title : "");

    {   /* the field right of the title, never over it (Field Day's NODE
         * title was cut by it, 2026-12-18); a title too long for both is
         * cut short with dots instead */
        int title_w = title ? (int)lv_text_get_width(title, (uint32_t)strlen(title), &ui_font_bold_18, 0) : 0;
        int x = TITLE_X + title_w + 10;

        if (x < FIELD_X)
            x = FIELD_X;
        if (x > W - 12 - FIELD_MIN_W) {
            x = W - 12 - FIELD_MIN_W;
            lv_obj_set_width(title_lbl, x - 8 - TITLE_X);
            lv_label_set_long_mode(title_lbl, LV_LABEL_LONG_DOT);
        }
        box = ui_box(card, x, 4, W - 12 - x, 24);
    }
    ui_panel_style(box, 4, 0x0A0E14, 0x0A0E14, UI_EDGE);
    field = ui_text(box, &ui_font_bold_16, UI_AMBER, "");
    lv_obj_align(field, LV_ALIGN_RIGHT_MID, -8, 0);
    offer = ui_text(box, &ui_font_semi_12, UI_DIM, "");
    lv_label_set_long_mode(offer, LV_LABEL_LONG_DOT);
    lv_obj_set_height(offer, lv_font_get_line_height(&ui_font_semi_12));
    lv_obj_align(offer, LV_ALIGN_LEFT_MID, 8, 0);

    if (kind == UI_ENTRY_DIGITS) {      /* 1 2 3 / 4 5 6 / 7 8 9 / DEL 0, ENT beside */
        static const char digits[12] = "123456789\b0";

        for (int i = 0; i < 11; i++) {
            int x = 14 + i % 3 * 84, y = TOP + i / 3 * 48;      /* 4 rows of 42 */

            b[0] = digits[i];
            if (digits[i] == '\b')
                key(card, x, y, 78, 42, tr(STR_ENTRY_DEL), '\b', false);
            else if (i < 11)
                key(card, x, y, 78, 42, b, digits[i], false);
        }
        key(card, 266, TOP, 90, 3 * 48 - 6, tr(STR_ENTRY_ENT), '\n', true);
        ui_popup_place_return(266, TOP + 3 * 48, 90, 42);       /* under ENT */
    } else {
        for (int r = 0; r < 4; r++)
            for (int c = 0; rows[r][c]; c++) {
                b[0] = rows[r][c];
                key(card, LEFT + c * GX, TOP + r * GY, KW, KH, b, rows[r][c], false);
            }
        key(card, LEFT + 8 * GX, TOP + 3 * GY, GX + KW, KH, tr(STR_ENTRY_DEL), '\b', false);
        if (kind == UI_ENTRY_LINE) {
            static const char marks[] = ".,?";

            for (int c = 0; marks[c]; c++) {
                b[0] = marks[c];
                key(card, LEFT + c * GX, TOP + 4 * GY, KW, KH, b, marks[c], false);
            }
            key(card, LEFT + 3 * GX, TOP + 4 * GY, 2 * GX + KW, KH, tr(STR_ENTRY_SPACE), ' ', false);
        } else {
            key(card, LEFT, TOP + 4 * GY, 5 * GX + KW, KH, tr(STR_ENTRY_SPACE), ' ', false);
        }
        key(card, LEFT + 6 * GX, TOP + 4 * GY, GX + KW, KH, tr(STR_ENTRY_ENT), '\n', true);
        ui_popup_place_return(LEFT + 8 * GX, TOP + 4 * GY, GX + KW, KH);   /* the last two */
    }
    show();
}

void ui_entry_open(const char *title, enum ui_entry_kind kind, const char *initial, int max,
                   void (*done)(const char *text))
{
    web_enter_ok = 0;                   /* the web-ENT mark is cleared at every open */
    open_core(title, kind, initial, max, done, 0);
}

void ui_entry_open_secret(const char *title, const char *initial, int max,
                          void (*done)(const char *text))
{
    open_core(title, UI_ENTRY_CALL, initial, max, done, 1);     /* masked and never mirrored (entry.h) */
}

void ui_entry_open_secret_digits(const char *title, int max, void (*done)(const char *text))
{
    open_core(title, UI_ENTRY_DIGITS, "", max, done, 1);        /* a PIN: as the passphrase's */
}

/* The PICTURE page: see pic_ui.h */
#include <string.h>
#include "menu_ui.h"
#include "pic.h"
#include "pic_ui.h"
#include "popup.h"
#include "sd_text.h"
#include "theme.h"
#include "sd_paths.h"
#include "lang.h"

#define KEYS_X   (LV_HOR_RES - 70)
#define ROWS     6
#define ROW_Y    82
#define ROW_H    26
#define LIST_W   (KEYS_X - 6)
#define SEL_BG   UI_SELECT               /* the row picked, as RECORD's */

static struct {
    lv_obj_t *root, *state, *what, *note, *view_text, *cap_text;
    lv_obj_t *row[ROWS], *row_name[ROWS], *row_kind[ROWS], *row_size[ROWS];
    lv_obj_t *viewer, *image, *shown;   /* the viewer; its picture or its text */
    void (*exit)(void);
    int sel, top;
    unsigned list_seq, view_seq;
    struct pic_status s;
    lv_image_dsc_t dsc;
} p;

static void set_text(lv_obj_t *o, const char *t)
{
    if (strcmp(lv_label_get_text(o), t))
        lv_label_set_text(o, t);
}

static void pick(int i)
{
    if (i >= p.s.n)
        i = p.s.n - 1;
    if (i < 0)
        i = 0;
    p.sel = i;
    if (p.sel < p.top)
        p.top = p.sel;
    if (p.sel >= p.top + ROWS)
        p.top = p.sel - ROWS + 1;
}

/* the viewer closed: the pixels no longer drawn, then given back */
static void close_viewer(void)
{
    if (!p.viewer)
        return;
    if (p.image)
        lv_image_cache_drop(&p.dsc);
    lv_obj_delete(p.viewer);
    p.viewer = p.image = p.shown = 0;
    pic_ask(PIC_UNVIEW, 0);
}

static void open_viewer(void)
{
    struct pic_file f;

    close_viewer();
    if (pic_list(p.sel, &f)) {
        menu_ui_note(tr(STR_PIC_PICTURE_NOTHING_TO_VIEW));
        return;
    }
    p.viewer = ui_box(p.root, 0, ROW_Y - 60, LIST_W, LV_VER_RES - 23 - (ROW_Y - 60));
    lv_obj_set_style_bg_opa(p.viewer, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(p.viewer, ui_c(0x000000), 0);
    lv_obj_add_flag(p.viewer, LV_OBJ_FLAG_CLICKABLE);  /* touches stop here */
    lv_obj_add_flag(p.viewer, LV_OBJ_FLAG_SCROLLABLE);  /* a long text: dragged */
    p.shown = ui_text(p.viewer, &ui_font_semi_12, UI_DIM, "");
    lv_label_set_text_fmt(p.shown, "%s ...", f.name);
    lv_obj_set_width(p.shown, LIST_W - 12);
    lv_label_set_long_mode(p.shown, LV_LABEL_LONG_WRAP);
    lv_obj_set_pos(p.shown, 6, 4);
    p.view_seq = p.s.view_seq;
    pic_ask(PIC_VIEW, f.name);
}

/* what the card's task made of PIC_VIEW, once */
static void viewer_update(void)
{
    if (!p.viewer || p.image || p.s.view == PIC_V_BUSY || p.s.view == PIC_V_NONE || p.s.view_seq == p.view_seq)
        return;
    p.view_seq = p.s.view_seq;
    if (p.s.view == PIC_V_IMAGE && pic_view_pixels()) {
        memset(&p.dsc, 0, sizeof p.dsc);
        p.dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
        p.dsc.header.cf = LV_COLOR_FORMAT_RGB565;
        p.dsc.header.w = (uint32_t)p.s.view_w;
        p.dsc.header.h = (uint32_t)p.s.view_h;
        p.dsc.header.stride = (uint32_t)p.s.view_w * 2;
        p.dsc.data_size = (uint32_t)(p.s.view_w * p.s.view_h * 2);
        p.dsc.data = (const uint8_t *)pic_view_pixels();
        p.image = lv_image_create(p.viewer);
        lv_image_set_src(p.image, &p.dsc);
        lv_obj_align(p.image, LV_ALIGN_CENTER, 0, 0);
        lv_label_set_text_fmt(p.shown, tr(STR_PIC_X), p.s.view_name, p.s.pic_w, p.s.pic_h);
        lv_obj_move_foreground(p.shown);
    } else {
        lv_label_set_text(p.shown, pic_view_text());
        lv_obj_set_style_text_color(p.shown, ui_c(p.s.view == PIC_V_FAILED ? UI_RED : UI_FG), 0);
    }
}

static void on_view(lv_event_t *e)
{
    (void)e;
    if (p.viewer)
        close_viewer();
    else
        open_viewer();
}

static void on_capture(lv_event_t *e)
{
    (void)e;
    pic_set_capture((p.s.capture + 1) % 3);     /* FAST, ANY, OFF */
}

static void on_up(lv_event_t *e)
{
    (void)e;
    pick(p.sel - 1);
}

static void on_down(lv_event_t *e)
{
    (void)e;
    pick(p.sel + 1);
}

static void on_row(lv_event_t *e)
{
    int i = p.top + (int)(intptr_t)lv_event_get_user_data(e);

    if (i == p.sel && i < p.s.n)
        open_viewer();                  /* a second touch */
    else
        pick(i);
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (p.viewer)
        close_viewer();
    else if (p.exit)
        p.exit();
}

static lv_obj_t *key(int y, int h, lv_event_cb_t cb)
{
    lv_obj_t *k = ui_box(p.root, KEYS_X, y, 64, h);

    ui_tile_style(k, cb ? UI_TILE_NORMAL : UI_TILE_OFF);
    if (cb) {
        lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(k, cb, LV_EVENT_CLICKED, 0);
    }
    return k;
}

void pic_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *k, *l;

    (void)top;
    memset(&p, 0, sizeof p);
    p.root = root;
    p.exit = exit;
    p.list_seq = (unsigned)-1;
    p.state = ui_text(root, &ui_font_bold_16, UI_DIM, "");
    lv_obj_set_pos(p.state, 8, 26);
    lv_obj_set_width(p.state, LIST_W - 8);
    lv_label_set_long_mode(p.state, LV_LABEL_LONG_CLIP);
    p.what = ui_text(root, &ui_font_semi_12, UI_AMBER,
                     tr(STR_PIC_ICOM_S_PICTURE_FORMAT));
    lv_obj_set_pos(p.what, 8, 46);
    p.note = ui_text(root, &ui_font_semi_12, UI_DIM, "");
    lv_obj_set_pos(p.note, 8, 62);
    lv_obj_set_width(p.note, LIST_W - 8);
    lv_label_set_long_mode(p.note, LV_LABEL_LONG_CLIP);
    for (int i = 0; i < ROWS; i++) {
        lv_obj_t *b = ui_box(root, 0, ROW_Y + i * ROW_H, LIST_W, ROW_H);

        lv_obj_set_style_border_side(b, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_border_color(b, ui_c(UI_EDGE), 0);
        lv_obj_set_style_bg_color(b, ui_c(SEL_BG), 0);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(b, on_row, LV_EVENT_CLICKED, (void *)(intptr_t)i);
        p.row[i] = b;
        p.row_name[i] = ui_text(b, &ui_font_bold_16, UI_FG, "");
        lv_obj_align(p.row_name[i], LV_ALIGN_LEFT_MID, 8, 0);
        p.row_kind[i] = ui_text(b, &ui_font_semi_14, UI_CYAN, "");
        lv_obj_align(p.row_kind[i], LV_ALIGN_RIGHT_MID, -110, 0);
        p.row_size[i] = ui_text(b, &ui_font_semi_14, UI_DIM, "");
        lv_obj_align(p.row_size[i], LV_ALIGN_RIGHT_MID, -8, 0);
    }
    k = key(24, 36, on_view);
    p.view_text = ui_text(k, &ui_font_bold_16, UI_FG, tr(STR_PIC_VIEW));
    lv_obj_center(p.view_text);
    k = key(64, 36, on_capture);
    l = ui_text(k, &ui_font_semi_12, UI_DIM, tr(STR_PIC_CAPTURE));
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 1);
    p.cap_text = ui_text(k, &ui_font_bold_16, UI_FG, "");
    lv_obj_align(p.cap_text, LV_ALIGN_BOTTOM_MID, 0, -1);
    k = key(104, 32, on_up);
    lv_obj_center(ui_text(k, &ui_font_bold_28, UI_FG, "\xE2\x96\xB2"));
    k = key(140, 32, on_down);
    lv_obj_center(ui_text(k, &ui_font_bold_28, UI_FG, "\xE2\x96\xBC"));
    k = key(176, 28, 0);                /* no sending: greyed, not a key */
    l = ui_text(k, &ui_font_semi_12, UI_FAINT, tr(STR_PIC_TX_LOCKED));
    lv_obj_center(l);
    ui_return_icon(key(208, UI_POPUP_RETURN_H, on_return));
    pic_ask(PIC_LOOK, 0);
}

static void rows(void)
{
    char t[24];

    for (int i = 0; i < ROWS; i++) {
        struct pic_file f;
        int at = p.top + i;

        if (pic_list(at, &f)) {
            set_text(p.row_name[i], at == 0 && i == 0 && p.s.looked ? tr(STR_PIC_NOTHING_RECEIVED_YET) : "");
            lv_obj_set_style_text_color(p.row_name[i], ui_c(UI_DIM), 0);
            set_text(p.row_kind[i], "");
            set_text(p.row_size[i], "");
            lv_obj_set_style_bg_opa(p.row[i], LV_OPA_TRANSP, 0);
            continue;
        }
        set_text(p.row_name[i], f.name);
        lv_obj_set_style_text_color(p.row_name[i], ui_c(UI_FG), 0);
        set_text(p.row_kind[i], f.jpg ? tr(STR_PIC_JPEG) : p.s.capturing && !strcmp(f.name, p.s.name) ? tr(STR_PIC_KEEPING) : tr(STR_PIC_RAW));
        sd_text_bytes(t, sizeof t, f.bytes);
        set_text(p.row_size[i], t);
        lv_obj_set_style_bg_opa(p.row[i], at == p.sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
}

void pic_ui_update(void)
{
    static const uint16_t cap[] = { STR_PIC_OFF, STR_PIC_FAST, STR_PIC_ANY };
    char t[80], u[16];
    uint32_t bytes;

    if (!p.root)
        return;
    pic_status(&p.s);
    if (p.s.list_seq != p.list_seq) {
        p.list_seq = p.s.list_seq;
        pick(p.sel);
    }
    bytes = p.s.fast_bytes + p.s.simple_bytes;
    sd_text_bytes(u, sizeof u, bytes);
    if (!p.s.open)
        lv_snprintf(t, sizeof t, tr(STR_PIC_NO_CARD_NOTHING_CAN));
    else if (p.s.capture == PIC_CAP_OFF)
        lv_snprintf(t, sizeof t, tr(STR_PIC_CAPTURE_OFF));
    else if (p.s.in_call && p.s.parts_all)
        lv_snprintf(t, sizeof t, tr(STR_PIC_RX_PICTURE), p.s.from[0] ? p.s.from : "?", p.s.parts, p.s.parts_all);
    else if (p.s.in_call && p.s.capturing)
        lv_snprintf(t, sizeof t, tr(STR_PIC_RX_DATA_KEPT), p.s.from[0] ? p.s.from : "?", u);
    else if (p.s.in_call)
        lv_snprintf(t, sizeof t, tr(STR_PIC_RX_DATA), p.s.from[0] ? p.s.from : "?", u);
    else
        lv_snprintf(t, sizeof t, tr(STR_PIC_LISTENING_FOR_D_STAR));
    set_text(p.state, t);
    lv_obj_set_style_text_color(p.state, ui_c(p.s.capturing ? UI_GREEN : p.s.in_call ? UI_FG : UI_DIM), 0);
    if (p.s.note[0])
        lv_snprintf(t, sizeof t, "%s", p.s.note);
    else {
        char where[24];

        sdp_path(SDP_PICTURE, SDP_AT_WRITE, where, sizeof where);
        lv_snprintf(t, sizeof t, tr(STR_PIC_CALLS_WITH_DATA_GO), where);
    }
    set_text(p.note, t);
    lv_obj_set_style_text_color(p.note, ui_c(p.s.error ? UI_RED : UI_DIM), 0);
    set_text(p.cap_text, tr_id(cap[p.s.capture >= 0 && p.s.capture <= 2 ? p.s.capture : 0]));
    lv_obj_set_style_text_color(p.cap_text, ui_c(p.s.capture == PIC_CAP_OFF ? UI_FAINT : UI_CYAN), 0);
    set_text(p.view_text, p.viewer ? tr(STR_PIC_CLOSE) : tr(STR_PIC_VIEW));
    lv_obj_set_style_text_color(p.view_text, ui_c(p.viewer || p.s.n ? UI_FG : UI_FAINT), 0);
    viewer_update();
    rows();
}

void pic_ui_dial(int steps)
{
    if (!p.viewer)
        pick(p.sel + steps);
}

void pic_ui_push(void)
{
    if (!p.viewer)
        open_viewer();
}

int pic_ui_back(void)
{
    if (!p.viewer)
        return 0;
    close_viewer();
    return 1;
}

void pic_ui_closed(void)
{
    if (p.image)
        lv_image_cache_drop(&p.dsc);
    if (p.viewer)
        pic_ask(PIC_UNVIEW, 0);         /* the root, the viewer with it, already deleted */
    p.viewer = p.image = p.shown = 0;
    p.root = 0;
}

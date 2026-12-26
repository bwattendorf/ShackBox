/* The METER page: see meter_ui.h. It only reads the backend. */
#include "FreeRTOS.h"
#include "task.h"
#include "charger.h"
#include "lib.h"
#include "meters.h"
#include "popup.h"
#include "radio.h"
#include "tx_guard.h"
#include "theme.h"
#include "meter_ui.h"
#include "lang.h"

#define ROW_H   24
#define TAG_X   10
#define BAR_X   62
#define BAR_W   226
#define BAR_HT  8
#define VAL_X   296
#define DARK    UI_METER_DARK           /* a bar's unlit part, as ui/meter.c */
#define COL_X   (LV_HOR_RES - 10 - UI_POPUP_RETURN_W)

enum { R_S, R_PO, R_SWR, R_ALC, R_COMP, R_VD, R_ID, R_IBAT, R_TEMP, R_N };

static const struct {
    const char *tag;
    uint8_t colour;                     /* the bar's role (theme_set.h) */
    int red;                            /* lit past this position: red (1001 never) */
} rows[R_N] = {
    [R_S] = { "S", UIR_GREEN, 1001 },
    [R_PO] = { "Po", UIR_AMBER, 1001 },
    [R_SWR] = { "SWR", UIR_CYAN, 333 },  /* SWR 2 */
    [R_ALC] = { "ALC", UIR_CYAN, 1001 },
    [R_COMP] = { "COMP", UIR_CYAN, 1001 },
    [R_VD] = { "VD", UIR_CYAN, 1001 },
    [R_ID] = { "ID", UIR_CYAN, 751 },    /* 3 A */
    [R_IBAT] = { "IBAT", UIR_CYAN, 751 },
    [R_TEMP] = { "TEMP", UIR_CYAN, TX_GUARD_TEMP_STOP - 1 },    /* no transmit from here up */
};

static struct {
    lv_obj_t *root, *fill[R_N], *peak[R_N], *val[R_N], *state, *state_text;
    struct meters_peak held[R_N];
    int pos_shown[R_N], peak_shown[R_N], red_shown[R_N];
    uint32_t colour_shown[R_N];
    char text[R_N][16];
    int tx_shown;
    void (*exit)(void);
} m;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

static void on_return(lv_event_t *e)
{
    (void)e;
    if (m.exit)
        m.exit();
}

void meter_ui_build(lv_obj_t *root, int top, void (*exit)(void))
{
    lv_obj_t *k, *l;

    m.root = root;
    m.exit = exit;
    m.tx_shown = -1;
    for (int i = 0; i < R_N; i++) {
        int y = top + 4 + i * ROW_H;
        lv_obj_t *bar;

        l = ui_text(root, &ui_font_bold_16, UI_AMBER, rows[i].tag);
        lv_obj_set_pos(l, TAG_X, y + 2);
        bar = ui_box(root, BAR_X, y + 8, BAR_W, BAR_HT);
        lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(bar, ui_c(DARK), 0);
        m.fill[i] = ui_box(bar, 0, 0, 0, BAR_HT);
        lv_obj_set_style_bg_opa(m.fill[i], LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(m.fill[i], ui_c(ui_th[rows[i].colour]), 0);
        m.peak[i] = ui_box(bar, 0, 0, 2, BAR_HT);
        lv_obj_set_style_bg_opa(m.peak[i], LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(m.peak[i], ui_c(UI_FG), 0);
        lv_obj_add_flag(m.peak[i], LV_OBJ_FLAG_HIDDEN);
        if (i == R_TEMP) {              /* stock's two levels: power down, no transmit (tx_guard.h) */
            static const struct { short at; uint8_t colour; } mark[2] = {
                { TX_GUARD_TEMP_DOWN, UIR_AMBER }, { TX_GUARD_TEMP_STOP, UIR_RED },
            };

            for (int j = 0; j < 2; j++) {
                lv_obj_t *k2 = ui_box(bar, mark[j].at * BAR_W / METERS_FULL, 0, 2, BAR_HT);

                lv_obj_set_style_bg_opa(k2, LV_OPA_COVER, 0);
                lv_obj_set_style_bg_color(k2, ui_c(ui_th[mark[j].colour]), 0);
            }
        }
        m.val[i] = ui_text(root, &ui_font_bold_16, UI_FG, "");
        lv_obj_set_pos(m.val[i], VAL_X, y + 2);
        meters_peak_reset(&m.held[i]);
        m.pos_shown[i] = m.peak_shown[i] = -2;
        m.red_shown[i] = -1;
        m.colour_shown[i] = 0xFFFFFFFFu;
        m.text[i][0] = 0;
    }
    /* receiving or transmitting, as the radio says */
    m.state = ui_box(root, COL_X, top + 6, UI_POPUP_RETURN_W, 30);
    ui_tile_style(m.state, UI_TILE_OFF);
    m.state_text = ui_text(m.state, &ui_font_bold_16, UI_FG, "");
    lv_obj_center(m.state_text);
    l = ui_text(root, &ui_font_semi_12, UI_DIM, tr(STR_METER_PO_SWR_ALC_ID));
    lv_obj_set_pos(l, COL_X + 4, top + 44);
    lv_obj_update_layout(root);
    k = ui_box(root, COL_X, lv_obj_get_height(root) - UI_POPUP_RETURN_H - 4, UI_POPUP_RETURN_W,
               UI_POPUP_RETURN_H);
    ui_tile_style(k, UI_TILE_NORMAL);
    lv_obj_set_style_bg_color(k, ui_c(UI_PRESSED), LV_STATE_PRESSED);
    lv_obj_add_flag(k, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(k, on_return, LV_EVENT_CLICKED, 0);
    ui_return_icon(k);
    meter_ui_update();
}

void meter_ui_closed(void)
{
    m.root = 0;
}

/* row @i: the bar at @pos (-1 dark), its figures @text in @colour */
static void show(int i, int pos, const char *text, uint32_t colour, uint32_t t)
{
    int pk = meters_peak_feed(&m.held[i], pos, t);
    int red = pos > rows[i].red;

    if (pos != m.pos_shown[i]) {
        m.pos_shown[i] = pos;
        lv_obj_set_width(m.fill[i], pos <= 0 ? 0 : pos * BAR_W / METERS_FULL);
    }
    if (red != m.red_shown[i]) {
        m.red_shown[i] = red;
        lv_obj_set_style_bg_color(m.fill[i], ui_c(red ? UI_RED : ui_th[rows[i].colour]), 0);
    }
    if (pk != m.peak_shown[i]) {
        m.peak_shown[i] = pk;
        if (pk <= 0 || pk <= pos)
            lv_obj_add_flag(m.peak[i], LV_OBJ_FLAG_HIDDEN);
        else {
            lv_obj_set_x(m.peak[i], pk * (BAR_W - 2) / METERS_FULL);
            lv_obj_remove_flag(m.peak[i], LV_OBJ_FLAG_HIDDEN);
        }
    }
    if (strcmp(text, m.text[i])) {
        format(m.text[i], sizeof m.text[i], "%s", text);
        lv_label_set_text(m.val[i], text);
    }
    if (colour != m.colour_shown[i]) {
        m.colour_shown[i] = colour;
        lv_obj_set_style_text_color(m.val[i], ui_c(colour), 0);
    }
}

void meter_ui_update(void)
{
    char t[16];
    uint32_t now = now_ms();
    int tx = radio_tx.on != 0, band = radio.band, v;

    if (!m.root)
        return;
    if (tx != m.tx_shown) {
        m.tx_shown = tx;
        ui_tile_style(m.state, tx ? UI_TILE_AMBER : UI_TILE_OFF);
        lv_label_set_text(m.state_text, tx ? tr(STR_METER_TX) : tr(STR_METER_RX));
        lv_obj_set_style_text_color(m.state_text, ui_c(tx ? UI_RED : UI_GREEN), 0);
    }

    /* the S-meter, receiving */
    v = !tx && radio.rx && radio.smeter >= 0 ? radio_smeter_db(radio.smeter) : METERS_S_NONE;
    show(R_S, meters_s_pos(v), tx ? tr(STR_METER_RX_ONLY) : meters_s_text(t, sizeof t, v), tx ? UI_DIM : UI_FG, now);

    /* the transmit meters: radio_tx.now, as the main screen's (radio_ui.c) */
    if (tx) {
        int forl = radio_tx.now[0], g = radio_tx_gamma(band, forl, radio_tx.now[1]);

        v = radio_tx_po_mw(band, forl);
        show(R_PO, meters_po_pos(v), meters_milli_text(t, sizeof t, v, 2, "W"), UI_FG, now);
        v = radio_tx_swr_x10(g);
        show(R_SWR, meters_swr_pos(g), meters_swr_text(t, sizeof t, v), UI_FG, now);
        v = radio_tx_alc_pct(band, radio_tx.alcl);
        show(R_ALC, meters_pct_pos(v), meters_pct_text(t, sizeof t, v), UI_FG, now);
        v = radio_tx_id_ma(radio_tx.now[2]);
        show(R_ID, meters_amp_pos(v), meters_milli_text(t, sizeof t, v, 2, "A"), UI_FG, now);
    } else {
        show(R_PO, -1, tr(STR_METER_TX_ONLY), UI_DIM, now);
        show(R_SWR, -1, tr(STR_METER_TX_ONLY), UI_DIM, now);
        show(R_ALC, -1, tr(STR_METER_TX_ONLY), UI_DIM, now);
        show(R_ID, -1, tr(STR_METER_TX_ONLY), UI_DIM, now);
    }
    show(R_COMP, -1, tr(STR_METER_NOT_READ), UI_FAINT, now);

    /* the supply, as the status bar's */
    v = radio_vd_mv;
    show(R_VD, meters_vd_pos(v), meters_milli_text(t, sizeof t, v, 1, "V"), UI_FG, now);
    /* out of the battery, the charger's ADC (once a second, charger_poll) */
    v = charger.ok ? charger.idchg_ma : -1;
    show(R_IBAT, meters_amp_pos(v), meters_milli_text(t, sizeof t, v, 2, "A"), UI_FG, now);
    {   /* the PA's thermistor, in its own counts (how many degrees they are is not known): higher is hotter */
        struct tx_guard_thermal h;

        tx_guard_thermal(&h);
        format(t, sizeof t, "%d", h.counts);
        show(R_TEMP, h.counts > METERS_FULL ? METERS_FULL : h.counts,
             h.counts < 0 || h.late == 2 ? tr(STR_METER_NOT_READ) : t,
             h.counts < 0 || h.late == 2 ? UI_FAINT : h.stop ? UI_RED : h.down ? UI_AMBER : UI_FG, now);
    }
}

/* app/dvmode_ui.c itself, its page never drawn: a receive filter changed by
 * the MAIN dial, a key, the RX group list's entry (tests/test_cp_pages.c) */
void vPortFree(void *p);
#include "../../app/dvmode_ui.c"

/* what draws, and the receivers' counts: nothing here */
struct dmr_stats dmr_stats;
struct ysf_stats ysf_stats;
struct p25_stats p25_stats;
struct nxdn_stats nxdn_stats;
struct m17_stats m17_stats;
__typeof__(ui_th) ui_th;
void dv_tx_line(const struct dv_tx_cfg *c, int mode, char *out, int size) { (void)c; (void)mode; out[0] = 0; (void)size; }
void ui_entry_open(const char *title, enum ui_entry_kind kind, const char *initial, int max, void (*done)(const char *text))
{ (void)title; (void)kind; (void)initial; (void)max; (void)done; }
void ui_entry_web_enter_ok(void) { }
void ui_tile_style(lv_obj_t *o, enum ui_tile_look look) { (void)o; (void)look; }
void lv_label_set_text(lv_obj_t *o, const char *text) { (void)o; (void)text; }
lv_color_t lv_color_hex(uint32_t c) { (void)c; return (lv_color_t){ 0 }; }
void lv_obj_set_style_bg_color(lv_obj_t *o, lv_color_t v, lv_style_selector_t s) { (void)o; (void)v; (void)s; }
void lv_obj_set_style_text_color(lv_obj_t *o, lv_color_t v, lv_style_selector_t s) { (void)o; (void)v; (void)s; }

/* @how 0 the dial, 1 the row's up key, 2 the entry's ENT: DMR's first row */
extern int page_key;                    /* lv_event_get_user_data (dvrpt_page.c) */
void dvmode_page_filter(int how)
{
    static int root, n;
    char list[16];

    d.root = (lv_obj_t *)&root;
    d.mode = DVMODE_DMR;
    d.pick = 0;
    if (how == 0)
        dvmode_ui_dial(1);
    else if (how == 1)
        page_key = K_UP, on_key(0);
    else {
        format(list, sizeof list, "9 %d", 100 + n++ % 100);     /* another each time */
        grp_done(list);
    }
    d.root = 0;
}

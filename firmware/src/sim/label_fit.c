/* The label-fit host test's render harness (tools/test_label_fit.py), for
 * the receive-only card apps that the screen simulator cannot build because
 * their decoder is the Rust library (CWSKIM.BIN, WEFAX.BIN, ALE.BIN): here the app's
 * screen is built with the real LVGL and fonts, the library stood in for,
 * and the layout checked by fit.c (sim_fit_all: every object, since these
 * apps draw straight on the screen). One program is built per app
 * (sim/sim.mk), the app chosen by the app_def it is linked with.
 *
 * It prints fit.c's "fit: ... " lines and "fit: N faults" for the screen as
 * built, then "wide: '<caption>' W>MAX" for any caption the app can show at
 * run time (not only the one on screen now) that will not fit a key, and
 * "labels: N over". WEFAX's list of stations is opened too, a long name
 * picked. With a file name it also writes the last screen there (PPM). The
 * test fails on any fit fault or any caption over. */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include "app_kit.h"
#include "kit_radio.h"
#include "lvgl.h"
#include "sim.h"
#include "kit_station.h"
#include "stn_touch.h"
#include "ale_run.h"

/* the station page (apps/kit/kit_station.c) is not drawn here */
const struct kit_station_if kit_station;
void stn_touch(lv_obj_t *obj, int how, stn_pick_fn pick, intptr_t user)
{
    (void)obj, (void)how, (void)pick, (void)user;
}

/* --------------------------------------------------- the library stood in for */
/* the skimmer (CWSKIM, apps/cwskim/skim_run.h) and the weather fax (WEFAX,
 * apps/wefax/wefax_run.h): the decoders are not built here, so these return
 * made-up but roomy values, enough for the screen to fill. */
struct skim_spot_line;
struct skim_chan_line;
struct skim_view;
int skim_run_start(void) { return 0; }
void skim_run_audio(const int16_t *x, int n) { (void)x; (void)n; }
int skim_run_watch(const char *t, int n) { (void)t; (void)n; return 0; }
uint32_t skim_run_rf(uint32_t hz, int mode, int pitch, int32_t off)
{ (void)mode; (void)pitch; (void)off; return hz; }
int skim_run_next(void *l) { (void)l; return 0; }
void skim_run_view(void *v) { (void)v; }

struct wefax_status;
void wefax_run_audio(const int16_t *x, int n) { (void)x; (void)n; }
int wefax_run_start(void *w, uint32_t n) { (void)w; (void)n; return 0; }
void wefax_run_status(void *s) { (void)s; }
int wefax_run_set_lpm(int l) { return l; }
void wefax_run_auto_slant(int on) { (void)on; }
void wefax_run_reset(void) { }
int wefax_run_next_lpm(int c) { return c; }
const uint8_t *wefax_run_rows(uint32_t *n) { static uint8_t z[8]; *n = 0; return z; }
uint32_t sbx_wefax_work_size(void) { return 60000; }

/* ALE (apps/ale/ale_run.h): a full list, calls as long as they come */
const uint32_t ale_chan_hz[ALE_CHANS] = { 3596000, 7102000, 10145500, 14109000, 18106000, 21096000, 24926000, 28146000 };
int ale_run_start(void *w, uint32_t n) { (void)w; (void)n; return 0; }
void ale_run_reset(void) { }
void ale_run_audio(const int16_t *x, int n) { (void)x; (void)n; }
void ale_run_dial(uint32_t hz) { (void)hz; }
void ale_run_view(struct ale_view *v) { memset(v, 0, sizeof *v); }
const char *ale_run_type(int k) { (void)k; return "TWAS"; }
int ale_chan_next(int at, uint32_t skip) { (void)skip; return (at + 1) % ALE_CHANS; }

/* --------------------------------------------------- the radio and kit stood in for */
static struct kit_rx the_rx = { .hz = 14025300, .mode = KIT_CW, .up = 1, .cw_pitch = 600 };
int app_kit_radio_up(void) { return 1; }
void app_kit_exit(void) { }
int kit_out_qso(const char *call, const char *grid, const char *mode, const char *submode,
                const char *rst_sent, const char *rst_rcvd)
{
    (void)call; (void)grid; (void)mode; (void)submode; (void)rst_sent; (void)rst_rcvd;
    return 0;
}
/* the LOG confirm card (apps/kit/kit_qso.c) is a run-time popup, not part of
 * the app's own screen the fit test checks, so it is stood in for here */
void kit_qso_log(const char *call, const char *mode, const char *submode,
                 const char *rst_sent, const char *rst_rcvd)
{
    (void)call; (void)mode; (void)submode; (void)rst_sent; (void)rst_rcvd;
}
void kit_qso_set_busy(int (*sending)(void)) { (void)sending; }
int kit_rx_audio(int r, void (*t)(int16_t)) { (void)r; (void)t; return 0; }
int kit_rx_get(int r, struct kit_rx *o) { (void)r; *o = the_rx; return 0; }
int kit_rx_can(int r, uint32_t hz, int m) { (void)r; (void)hz; (void)m; return 1; }
int kit_rx_tune(int r, uint32_t hz, int m) { (void)r; the_rx.hz = hz; the_rx.mode = m; return 0; }
void rx_feed_sample(int16_t s) { (void)s; }
int rx_feed_start(void (*o)(const int16_t *, int)) { (void)o; return 0; }
void rx_feed_pump(uint32_t n) { (void)n; }
void rx_feed_seek(uint32_t n) { (void)n; }
uint32_t rx_feed_written(void) { return 0; }
uint32_t rx_feed_lost(void) { return 0; }
int fat_load(uint32_t a, uint32_t b, uint8_t *c, uint32_t d) { (void)a; (void)b; (void)c; (void)d; return -1; }
int sdp_find(int a, const char *b, uint32_t *c, uint32_t *d, uint32_t *e)
{ (void)a; (void)b; (void)c; (void)d; (void)e; return -1; }
void say(const char *f, ...) { (void)f; }
unsigned long parse_number(const char *s, int b, int *ok) { (void)s; (void)b; if (ok) *ok = 0; return 0; }
void rtos_recover(const char *why) { (void)why; for (;;) ; }
uint32_t sim_ms;
int same_text(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return 0;
    return *a == *b;
}

/* FreeRTOS: the app's task is not started here (the screen is drawn from
 * what gui_build sets and gui_tick reads with no task behind it) */
typedef void *TaskHandle_t;
unsigned xTaskGetTickCount(void) { return 0; }
int xTaskCreate(void *a, const char *b, unsigned c, void *d, unsigned e, void **f)
{ (void)a; (void)b; (void)c; (void)d; (void)e; if (f) *f = 0; return 1; }
void vTaskDelay(unsigned t) { (void)t; }
unsigned uxTaskGetStackHighWaterMark(void *t) { (void)t; return 0; }

/* --------------------------------------------------- the screen */
static uint16_t draw_buffer[480 * 40], shown[272][480];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *p)
{
    const uint16_t *s = (const uint16_t *)p;

    for (int y = a->y1; y <= a->y2; y++)
        for (int x = a->x1; x <= a->x2; x++)
            shown[y][x] = *s++;
    lv_display_flush_ready(d);
}

static void picture(const char *file)
{
    FILE *f = fopen(file, "wb");

    if (!f)
        return;
    lv_obj_invalidate(lv_screen_active());
    lv_refr_now(0);
    fprintf(f, "P6 480 272 255\n");
    for (int i = 0; i < 480 * 272; i++) {
        uint16_t c = shown[i / 480][i % 480];

        fputc((c >> 11) * 255 / 31, f);
        fputc((c >> 5 & 63) * 255 / 63, f);
        fputc((c & 31) * 255 / 31, f);
    }
    fclose(f);
}

/* the key with caption @t under @o, 0 none */
static lv_obj_t *key(lv_obj_t *o, const char *t)
{
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
        lv_obj_t *c = lv_obj_get_child(o, (int32_t)i), *k;

        if (lv_obj_check_type(c, &lv_label_class) && same_text(lv_label_get_text(c), t))
            return o;
        if ((k = key(c, t)))
            return k;
    }
    return 0;
}

static void press(const char *t)
{
    lv_obj_t *k = key(lv_screen_active(), t);

    if (!k) {
        printf("wide: no key '%s' 1>0\n", t);
        return;
    }
    lv_obj_send_event(k, LV_EVENT_CLICKED, 0);
}
static uint32_t tick(void) { return sim_ms; }

/* the width of one key in a row of @n keys along the bottom (rx_ui.c) */
static int key_w(int n) { return (480 - 6 - n * 6) / n; }

/* the captions each app can show at run time, besides the ones on screen as
 * it opens (which fit.c's render pass above checks): the row has five keys */
static const char *const cwskim_dyn[] = { "PAUSE", "RESUME", 0 };
static const char *const wefax_dyn[] = {
    "LPM 60", "LPM 90", "LPM 120", "LPM 240", "TOP", "LATEST", "SLANT ON", "SLANT OFF", 0
};
static const char *const ale_dyn[] = { "SCANNING", "SCAN", "SKIP", "SKIPPED", 0 };

static int measure(const char *const *caps, int kw)
{
    int over = 0;

    for (int i = 0; caps[i]; i++) {
        int w = (int)lv_text_get_width(caps[i], (uint32_t)strlen(caps[i]), &lv_font_montserrat_14, 0);

        if (w > kw) {
            printf("wide: '%s' %d>%d\n", caps[i], w, kw);
            over++;
        }
    }
    return over;
}

int main(int argc, char **argv)
{
    const struct app_def *ad = &app_def;
    const char *const *dyn;
    int over;

    for (unsigned i = 0; i < sizeof draw_buffer / sizeof draw_buffer[0]; i++)
        draw_buffer[i] = 0;
    lv_init();
    lv_tick_set_cb(tick);
    lv_display_t *disp = lv_display_create(480, 272);
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(disp, draw_buffer, 0, sizeof draw_buffer, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush);

    if (ad->start)
        ad->start();
    if (ad->card_ready)
        ad->card_ready();
    if (ad->gui_build)
        ad->gui_build(lv_screen_active());
    if (ad->gui_tick)
        ad->gui_tick();
    printf("app %s\n", ad->name);
    sim_fit_all();
    if (same_text(ad->name, "WEFAX")) {
        press("STATION");
        press("Kodiak NOJ");
        /* the list covers the chart's words on purpose (an opaque panel, the
         * last child): those out of the way, the rest must fit */
        for (uint32_t i = 0; i + 1 < lv_obj_get_child_count(lv_screen_active()); i++) {
            lv_obj_t *c = lv_obj_get_child(lv_screen_active(), (int32_t)i);

            if (lv_obj_check_type(c, &lv_label_class) && lv_obj_get_y(c) >= 29 && lv_obj_get_y(c) < 227)
                lv_obj_add_flag(c, LV_OBJ_FLAG_HIDDEN);
        }
        printf("the stations\n");
        sim_fit_all();
    }
    if (argc > 1)
        picture(argv[1]);

    dyn = same_text(ad->name, "ALE") ? ale_dyn : same_text(ad->name, "WEFAX") ? wefax_dyn : cwskim_dyn;
    over = measure(dyn, key_w(5));
    printf("labels: %d over\n", over);
    return 0;
}

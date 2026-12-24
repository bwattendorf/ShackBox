/* WEFAX.BIN's work: see wefax_run.h */
#include <string.h>
#include "shackbox_wefax.h"
#include "wefax_run.h"

static uint8_t rows[WEFAX_ROWS][WEFAX_VIEW_W];
static uint32_t acc[WEFAX_VIEW_W];      /* the row being made: its lines' sums */

static struct {
    int on, state, ioc, lpm, auto_slant;
    volatile uint32_t rows;             /* rows made (the screen reads it) */
    uint32_t lines, acc_lines, started, charts;
    uint32_t samples;
} w;

/* the library's callbacks (the app's task, inside sbx_wefax_rx_push) */
static void on_start(int ioc)
{
    w.ioc = ioc;
    w.state = WEFAX_PHASING;
    w.rows = 0;
    w.lines = w.acc_lines = 0;
    memset(acc, 0, sizeof acc);
    w.started++;
}

/* line @y in, @width pixels: summed into the row, the row out when the
 * chart's shape says (a row every width / WEFAX_VIEW_W lines) */
static void on_line(int y, const uint8_t *grey, int width)
{
    uint32_t want;

    if (width <= 0 || !grey)
        return;
    w.state = WEFAX_CHART;
    w.lines = (uint32_t)y + 1;
    for (int x = 0; x < WEFAX_VIEW_W; x++) {
        int a = x * width / WEFAX_VIEW_W, b = (x + 1) * width / WEFAX_VIEW_W;
        uint32_t s = 0;

        if (b <= a)
            b = a + 1;
        for (int i = a; i < b && i < width; i++)
            s += grey[i];
        acc[x] += s * 16u / (uint32_t)(b - a);  /* the pixel's mean, x 16 */
    }
    w.acc_lines++;
    /* the rows the lines so far are worth, as the chart's shape is: a
       line is 1/width of its width high */
    want = (uint32_t)((uint64_t)w.lines * WEFAX_VIEW_W / (uint32_t)width);
    if (want > w.rows && w.rows < WEFAX_ROWS) {
        uint8_t *r = rows[w.rows];

        for (int x = 0; x < WEFAX_VIEW_W; x++) {
            uint32_t v = acc[x] / (w.acc_lines * 16u);

            r[x] = (uint8_t)(v > 255 ? 255 : v);
        }
        __asm__ volatile("" ::: "memory");  /* the row in place before the count */
        w.rows++;
        memset(acc, 0, sizeof acc);
        w.acc_lines = 0;
    }
}

static void on_end(int lost)
{
    w.state = lost ? WEFAX_LOST : WEFAX_DONE;
    w.charts++;
}

int wefax_run_start(void *work, uint32_t len)
{
    memset(&w, 0, sizeof w);
    w.lpm = 120;
    w.auto_slant = 1;
    if (!work || len < sbx_wefax_work_size() || sbx_wefax_work_init(work, len))
        return -1;
    sbx_wefax_rx_set(on_start, on_line, on_end);
    sbx_wefax_rx_set_lpm(w.lpm);
    sbx_wefax_rx_auto_slant(1);
    sbx_wefax_rx_reset();
    w.on = 1;
    return 0;
}

void wefax_run_stop(void)
{
    if (w.on)
        sbx_wefax_work_done();
    w.on = 0;
}

void wefax_run_reset(void)
{
    if (!w.on)
        return;
    sbx_wefax_rx_reset();
    w.state = WEFAX_WAITING;
}

int wefax_run_set_lpm(int lpm)
{
    if (!w.on || !sbx_wefax_rx_set_lpm(lpm))
        return 0;
    w.lpm = lpm;
    return 1;
}

void wefax_run_auto_slant(int on)
{
    if (!w.on)
        return;
    sbx_wefax_rx_auto_slant(on);
    w.auto_slant = on;
}

void wefax_run_audio(const int16_t *x, int n)
{
    if (!w.on || !x || n <= 0)
        return;
    sbx_wefax_rx_push(x, (uint32_t)n);
    w.samples += (uint32_t)n;
}

void wefax_run_status(struct wefax_status *s)
{
    memset(s, 0, sizeof *s);
    s->state = w.state;
    s->ioc = w.ioc;
    s->lpm = w.lpm;
    s->lines = w.lines;
    s->rows = w.rows;
    s->auto_slant = w.auto_slant;
    s->started = w.started;
    s->charts = w.charts;
    s->audio_ms = (uint32_t)((uint64_t)w.samples * 1000u / 12000u);
    if (w.on && w.started) {
        s->tuning_hz = sbx_wefax_rx_tuning_hz();
        s->slant_ppm = sbx_wefax_rx_slant_ppm();
    }
}

const uint8_t *wefax_run_rows(uint32_t *n)
{
    *n = w.rows;
    return &rows[0][0];
}

int wefax_run_next_lpm(int lpm)
{
    return lpm == 120 ? 90 : lpm == 90 ? 60 : lpm == 60 ? 240 : 120;
}

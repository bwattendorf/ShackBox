/* SET > SD Card > Bug report: see bug_card.h */
#define LOG_TAG "bug"
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "menu_ui.h"
#include "remote.h"
#include "sd_paths.h"
#include "settings.h"
#include "capture.h"
#include "charger.h"
#include "radio.h"
#include "sys_check.h"
#include "bug_report.h"
#include "bug_card.h"

#ifndef BUG_VERSION
#define BUG_VERSION "ShackBox APP.BIN, built " __DATE__
#endif

static volatile int asked, state = BUG_IDLE, last;
static struct sys_check_row check[SC_N];        /* System Check's lines as it was asked */

void bug_card_ask(void)
{
    if (state == BUG_BUSY)
        return;                         /* the last is still being written from check[] */
    sys_check_now(check);
    taskENTER_CRITICAL();
    asked = 1;
    state = BUG_BUSY;
    taskEXIT_CRITICAL();
}

int bug_card_state(int *result)
{
    if (result)
        *result = last;
    return state;
}

/* the log's last BUG_LOG_BYTES, a line at a time; the first, perhaps cut
 * where the part begins, left out */
struct tail {
    uint32_t at;
    int first;
};

static int next_line(void *ctx, char *out, int max)
{
    struct tail *t = ctx;
    int n;

    do
        n = log_read_line(&t->at, out, max);
    while (n > 0 && t->first-- > 0);
    return n;
}

static int save(void)
{
    static const char *const part[SC_N] = { "SD card", "memory chip", "FPGA", "DSP", "audio chips", "receiver",
                                            "battery", "satellites" };
    static char rows[SC_N][SC_TEXT + 8];        /* the remote task's alone */
    char tuned[48], up[24], shot[CAP_NAME_LEN + 1];
    struct settings s;
    struct bug_report_in in;
    struct tail t;
    char grid[sizeof s.ft8_grid + 1];
    uint32_t home, dir, size, head = log_head(), oldest = log_oldest();
    uint8_t *buf;
    int n, r;

    if (!heap_room(BUG_FILE_MAX) || !(buf = pvPortMalloc(BUG_FILE_MAX)))
        return E_NOMEM;
    settings_get(&s);
    memcpy(grid, s.ft8_grid, sizeof s.ft8_grid);
    grid[sizeof s.ft8_grid] = 0;
    memset(&in, 0, sizeof in);
    in.version = BUG_VERSION;
    in.page = menu_ui_page_before();    /* not SET's, where it is asked */
    for (int i = 0; i < SC_N; i++) {    /* with what is wrong marked */
        format(rows[i], sizeof rows[i], "%s%s", check[i].state == SC_BAD ? "BAD: " : check[i].state == SC_NOTE ?
               "NOTE: " : "", check[i].text);
        in.set_key[in.n_set] = part[i];
        in.set_val[in.n_set++] = rows[i];
    }
    format(tuned, sizeof tuned, "%u Hz, mode %d%s", (unsigned)radio.hz, radio.mode, radio_tx.on ? ", transmitting" : "");
    in.set_key[in.n_set] = "tuned";
    in.set_val[in.n_set++] = tuned;
    format(up, sizeof up, "%u min", (unsigned)((uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS / 60000));
    in.set_key[in.n_set] = "running for";
    in.set_val[in.n_set++] = up;
    in.set_key[in.n_set] = "power";
    in.set_val[in.n_set++] = charger_power() == CHARGER_ON_DC ? "DC" : charger_power() == CHARGER_ON_USB ? "USB" : "battery";
    capture_state(0, shot, sizeof shot);
    in.set_key[in.n_set] = "last screen capture";
    in.set_val[in.n_set++] = shot[0] ? shot : "none since the start";
    in.secret[0] = grid;                /* our grid, even 4 characters of it, never in the report */
    in.n_secret = 1;
    t.first = head - oldest > BUG_LOG_BYTES;
    t.at = t.first ? head - BUG_LOG_BYTES : oldest;
    in.next_line = next_line;
    in.ctx = &t;
    n = bug_report_build(&in, buf, BUG_FILE_MAX);
    r = n < 0 ? E_TOOBIG : 0;
    if (!r && (r = fat_find_in(0, SDP_NEW_HOME, 1, &home, &size)) == 0 &&
        fat_find_in(home, SDP_D_BUGS, 1, &dir, &size))
        r = fat_mkdir(home, SDP_D_BUGS, 0, 0, &dir);
    if (!r)
        r = fat_done(fat_write(dir, SDP_BUG_FILE, buf, (uint32_t)n, 0, 0));
    vPortFree(buf);
    if (r)
        LOGW("bug report not written: %s", error_name(r));
    else
        LOGI("bug report: " SDP_NEW_PATH "\\" SDP_D_BUGS "\\" SDP_BUG_FILE ", %d bytes", n);
    return r;
}

void bug_card_poll(void)
{
    if (!asked)
        return;
    asked = 0;
    last = save();
    state = last ? BUG_FAILED : BUG_DONE;
}

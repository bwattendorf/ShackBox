/* RTTY.BIN: RTTY receive and its transmit line, ShackBox's page
 * (app/rtty_ui.c) as a card app on the kit's page (apps/kit/kit_page.h,
 * docs/APP_PLATFORM.md). Its choices are ShackBox's settings, as they were.
 *
 * Transmit is as it was in ShackBox and nowhere else: a typed line on the
 * shared path (app/gen_tx.h) by app/rtty_tx.c, asked of tx_guard, Transmit
 * OFF refused first, locked until its bench check. apps/kit/kit_tx.c
 * sends its tones. */
#include "app_kit.h"
#include "dig_app.h"
#include "gen_tx.h"
#include "kit_page.h"
#include "kit_station.h"
#include "kit_tx.h"
#include "lang.h"
#include "log.h"
#include "remote.h"
#include "rtty_tx.h"
#include "rtty_ui.h"

#undef LOG_TAG
#define LOG_TAG "rttyapp"

static int cmd_rtty(int argc, char **argv)
{
    struct dig_rx_status s;
    struct kit_tx_stats t;

    (void)argv;
    if (argc)
        return CMD_USAGE;
    dig_rx_status(&s);
    kit_tx_stats(&t);
    say("RTTY: %s; lost %lu audio samples; %lu bytes of the decoder's stack never used\n",
        s.mode == DIG_OFF ? "off" : s.no_mem ? "no room" : s.bad ? "refused" : s.signal ? "a tone pair" : "no tones",
        (unsigned long)s.lost, (unsigned long)s.stack_free);
    say("  transmit signal: %lu samples sent, %lu lost, %lu bytes of its stack never used\n", (unsigned long)t.out,
        (unsigned long)t.lost, (unsigned long)t.stack_free);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "rtty", "", 0, "RTTY: the receiver's state", cmd_rtty },
    { "gen_tx", "[unlock|lock MODE]", 0, "the shared transmit path: its modes' bench locks (unlock: USB only, not saved)", gen_tx_cmd },
};

static void start(void)
{
    dig_app_start();
    if (kit_tx_start())
        LOGE("no room for the transmit signal's task");
}

/* another task's: the page is not touched, only a line on the air ended */
static void leaving(void)
{
    rtty_tx_stop();
}

static const struct kit_page page = {
    .title = STR_MENU_RTTY,
    .build = rtty_ui_build,
    .update = rtty_ui_update,
    .closed = rtty_ui_closed,          /* a line on the air ended too */
    .multi = rtty_ui_dial,             /* the mark, 10 Hz a step */
    .tune = &kit_tune_rtty,
};

const struct app_def app_def = {
    .name = "RTTY",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .radio_poll = kit_tx_poll,
    .leaving = leaving,
    .keep_tune = 1,
    .shell = &kit_page_shell,
    .page = &page,
    .station = &kit_station,            /* the station page, from a call touched */
};

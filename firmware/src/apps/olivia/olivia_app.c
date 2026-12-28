/* OLIVIA.BIN: Olivia receive and its transmit line, ShackBox's page
 * (app/olivia_ui.c) as a card app on the kit's page (apps/kit/kit_page.h,
 * docs/APP_PLATFORM.md). Its choices are ShackBox's settings, as they were.
 *
 * Transmit is as it was in ShackBox and nowhere else: a typed line on the
 * shared path (app/gen_tx.h) by app/olivia_tx.c, asked of tx_guard, Transmit
 * OFF refused first, locked until its bench check. apps/kit/kit_tx.c
 * sends its tones. */
#include "app_kit.h"
#include "gen_tx.h"
#include "kit_page.h"
#include "kit_station.h"
#include "kit_tx.h"
#include "lang.h"
#include "log.h"
#include "olivia_run.h"
#include "olivia_rx.h"
#include "olivia_tx.h"
#include "olivia_ui.h"
#include "remote.h"

#undef LOG_TAG
#define LOG_TAG "oliviaapp"

static int cmd_olivia(int argc, char **argv)
{
    struct olivia_rx_status s;
    struct kit_tx_stats t;

    (void)argv;
    if (argc)
        return CMD_USAGE;
    olivia_rx_status(&s);
    kit_tx_stats(&t);
    say("OLIVIA: %s, quality %d; lost %lu audio samples; %lu bytes of the receiver's stack never used\n",
        !s.on ? "off" : s.bad ? "refused" : s.locked ? "locked on a signal" : "searching", s.quality,
        (unsigned long)s.lost, (unsigned long)olivia_run_stack_free());
    say("  transmit signal: %lu samples sent, %lu lost, %lu bytes of its stack never used\n", (unsigned long)t.out,
        (unsigned long)t.lost, (unsigned long)t.stack_free);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "olivia", "", 0, "OLIVIA: the receiver's state", cmd_olivia },
    { "gen_tx", "[unlock|lock MODE]", 0, "the shared transmit path: its modes' bench locks (unlock: USB only, not saved)", gen_tx_cmd },
};

static void start(void)
{
    if (olivia_run_start())
        LOGE("no room for the receiver's task");
    if (kit_tx_start())
        LOGE("no room for the transmit signal's task");
}

/* another task's: the page is not touched, only a line on the air ended */
static void leaving(void)
{
    olivia_tx_stop();
}

static const struct kit_page page = {
    .title = STR_MENU_OLIVIA,
    .build = olivia_ui_build,
    .update = olivia_ui_update,
    .closed = olivia_ui_closed,          /* a line on the air ended too */
    .multi = olivia_ui_dial,             /* the centre, 10 Hz a step */
    .tune = &kit_tune_olivia,
};

const struct app_def app_def = {
    .name = "OLIVIA",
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

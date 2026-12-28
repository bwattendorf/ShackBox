/* PSK.BIN: PSK31 and PSK63 receive and its transmit line, ShackBox's page
 * (app/psk_ui.c) as a card app on the kit's page (apps/kit/kit_page.h,
 * docs/APP_PLATFORM.md). Its choices are ShackBox's settings, as they were.
 *
 * Transmit is as it was in ShackBox and nowhere else: a typed line on the
 * shared path (app/gen_tx.h) by app/psk_tx.c, asked of tx_guard, Transmit
 * OFF refused first, locked until its bench check. Its audio is
 * gen_tx's AUDIO carrier, compiled off until its bench check. */
#include "app_kit.h"
#include "dig_app.h"
#include "gen_tx.h"
#include "kit_page.h"
#include "kit_station.h"
#include "lang.h"
#include "log.h"
#include "psk_tx.h"
#include "psk_ui.h"
#include "remote.h"

#undef LOG_TAG
#define LOG_TAG "pskapp"

static int cmd_psk(int argc, char **argv)
{
    struct dig_rx_status s;

    (void)argv;
    if (argc)
        return CMD_USAGE;
    dig_rx_status(&s);
    say("PSK: %s, quality %d %%, carrier %d.%02d Hz; lost %lu audio samples; %lu bytes of the decoder's stack never used\n",
        s.mode == DIG_OFF ? "off" : s.no_mem ? "no room" : s.bad ? "refused" : s.signal ? "a signal" : "no signal",
        s.psk_quality, s.psk_centihz / 100, s.psk_centihz % 100, (unsigned long)s.lost, (unsigned long)s.stack_free);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "psk", "", 0, "PSK: the receiver's state", cmd_psk },
    { "gen_tx", "[unlock|lock MODE]", 0, "the shared transmit path: its modes' bench locks (unlock: USB only, not saved)", gen_tx_cmd },
};

static void start(void)
{
    dig_app_start();
}

/* another task's: the page is not touched, only a line on the air ended */
static void leaving(void)
{
    psk_tx_stop();
}

static const struct kit_page page = {
    .title = STR_MENU_PSK,
    .build = psk_ui_build,
    .update = psk_ui_update,
    .closed = psk_ui_closed,          /* a line on the air ended too */
    .multi = psk_ui_dial,             /* the carrier, 2 Hz a step */
    .tune = &kit_tune_psk,
};

const struct app_def app_def = {
    .name = "PSK",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .leaving = leaving,
    .keep_tune = 1,
    .shell = &kit_page_shell,
    .page = &page,
    .station = &kit_station,            /* the station page, from a call touched */
};

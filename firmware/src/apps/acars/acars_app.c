/* ACARS.BIN: aircraft text messages on the VHF airband, ShackBox's page
 * (acars_ui.c) as a card app on the kit's page (apps/kit/kit_page.h,
 * docs/APP_PLATFORM.md). Its channel and SAVE are ShackBox's settings, as
 * they were; the messages go to the card's ACARS folder. EXIT leaves the
 * radio where ShackBox had it, as the page did. Receive only. */
#include "acars_rx.h"
#include "acars_ui.h"
#include "app_kit.h"
#include "kit_page.h"
#include "lang.h"
#include "remote.h"

static int cmd_acars(int argc, char **argv)
{
    struct acars_rx_status s;

    if (argc)
        return CMD_USAGE;
    acars_rx_status(&s);
    say("ACARS: %s, %d messages kept, SAVE %s; %lu records written, %lu not\n",
        s.no_mem ? "no memory" : s.bad ? "refused" : s.run ? "running" : "off", s.n, s.save ? "on" : "off",
        (unsigned long)s.written, (unsigned long)s.card_lost);
    say("  lost %lu audio samples; %lu us of work a second of audio; nothing is sent\n", (unsigned long)s.lost,
        (unsigned long)s.us_per_s);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "acars", "", 0, "ACARS: the decoder's state and the messages kept (receive only)", cmd_acars },
};

static const struct kit_page page = {
    .title = STR_MENU_ACARS,
    .build = acars_ui_build,
    .update = acars_ui_update,
    .closed = acars_ui_closed,
    .multi = acars_ui_dial,             /* the message picked */
    .back = acars_ui_back,              /* the reader first */
};

const struct app_def app_def = {
    .name = "ACARS",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .card_poll = acars_rx_poll,
    .card_busy = acars_rx_busy,
    .shell = &kit_page_shell,
    .page = &page,
};

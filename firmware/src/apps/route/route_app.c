/* ROUTE.BIN: MENU > DIGITAL > ROUTE, ShackBox's page (route_ui.c) as a
 * card app on the kit's page (apps/kit/kit_page.h, docs/APP_PLATFORM.md):
 * the repeaters along your route (ROUTE.GPX or ROUTE.TXT in
 * \SHACKBOX\CONFIG), in travel order, from your own repeater list
 * (REPEATER.CSV). A row tunes the receiver (the repeater directory's own
 * tuning); nothing here keys or transmits.
 *
 * Arguments (lib/launch.h): none of its own. Receive only. */
#include "app_kit.h"
#include "kit_page.h"
#include "lang.h"
#include "remote.h"
#include "route_file.h"
#include "route_ui.h"

static int cmd_route(int argc, char **argv)
{
    int st = route_file_state();

    if (argc)
        return CMD_USAGE;
    say("ROUTE: %s; repeaters along your route from REPEATER.CSV; receive only, nothing is sent\n",
        st == RT_BUSY ? "reading the card" : st == RT_DONE ? "ready" : "idle");
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "route", "", 0, "ROUTE: the repeaters along your route (receive only)", cmd_route },
};

static int card_busy(void)
{
    return route_file_state() == RT_BUSY;   /* a read still under way */
}

static const struct kit_page page = {
    .title = STR_MENU_ROUTE,
    .build = route_ui_build,
    .update = route_ui_update,
    .closed = route_ui_closed,
};

const struct app_def app_def = {
    .name = "ROUTE",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .card_poll = route_file_poll,
    .card_busy = card_busy,
    .keep_tune = 1,
    .shell = &kit_page_shell,
    .page = &page,
};

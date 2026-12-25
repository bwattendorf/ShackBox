/* PROP.BIN: an HF propagation estimate, ShackBox's page (prop_ui.c) as a
 * card app on the kit's page (apps/kit/kit_page.h, docs/APP_PLATFORM.md).
 * A band-by-hour table of where the bands are likely open from the
 * operator's grid to a region or a typed grid, from the 10.7 cm solar
 * flux and the K index the operator types in and the time of day. It is an
 * ESTIMATE (crates/propagation), never measured data.
 *
 * Receive and display only: nothing here keys or transmits, asks gen_tx or
 * tunes the radio; it reaches the radio only for ShackBox's UTC at the
 * start (lib/handover.h, through the kit) and the GPS once it has the time.
 * Arguments (lib/launch.h): none of its own. */
#include "app_kit.h"
#include "kit_page.h"
#include "prop_ui.h"
#include "remote.h"
#include "str_id.h"

static int cmd_prop(int argc, char **argv)
{
    char line[160];

    (void)argv;
    if (argc)
        return CMD_USAGE;
    prop_ui_status(line, sizeof line);
    say("%s\n", line);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "prop", "", 0, "PROP: the current MUF/LUF estimate for the path (receive only)", cmd_prop },
};

static const struct kit_page page = {
    .title = STR_NAV_DIGI_PROP,
    .build = prop_ui_build,
    .update = prop_ui_update,
    .closed = prop_ui_closed,
    .main_dial = prop_ui_main_dial,     /* MAIN: the region (TO) */
    .multi = prop_ui_multi,             /* MULTI: the solar flux */
};

const struct app_def app_def = {
    .name = "PROP",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .keep_tune = 0,                     /* it never tunes: ShackBox comes back where it was */
    .shell = &kit_page_shell,
    .page = &page,
};

/* LOGSEND.BIN: LOG SEND, the LoTW certificate manager, as a card app on the
 * kit's page (apps/kit/kit_page.h, docs/APP_PLATFORM.md). It lists the
 * certificates sealed on the card (cert_store) and loads a new one from the
 * web page or the card (cert_recv, crates/tq8), sealing the private key under
 * the passphrase the ham typed on the radio.
 *
 * Receive side only: nothing here keys, transmits, asks gen_tx or tunes the
 * radio, and nothing is ever sent to a service. Sending the signed log is a
 * separate app (cloud/b4-log-upload). The passphrase is typed on the radio
 * and never leaves it (docs/LOGGING_DESIGN.md B5.7).
 *
 * Its name on the title bar is app_def.name until the "Register LOG SEND"
 * commit adds a str_id and the menu tile. Arguments (lib/launch.h): none. */
#include "app_kit.h"
#include "kit_page.h"
#include "logsend_ui.h"
#include "remote.h"

static int cmd_logsend(int argc, char **argv)
{
    char line[160];

    (void)argv;
    if (argc)
        return CMD_USAGE;
    logsend_ui_status(line, sizeof line);
    say("%s\n", line);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "logsend", "", 0, "LOG SEND: how many certificates are loaded (receive only)", cmd_logsend },
};

static const struct kit_page page = {
    .title = 0,                         /* the app's name, until the menu tile's str_id */
    .build = logsend_ui_build,
    .update = logsend_ui_update,
    .closed = logsend_ui_closed,
    .back = logsend_ui_back,            /* EXIT steps back through the load screens first */
};

const struct app_def app_def = {
    .name = "LOG SEND",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .keep_tune = 0,                     /* it never tunes */
    .shell = &kit_page_shell,
    .page = &page,
};

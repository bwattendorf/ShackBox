/* LOG.BIN: MENU > DIGITAL > LOG, a card app on the kit's page
 * (apps/kit/kit_page.h, docs/APP_PLATFORM.md). It shows the one whole-radio
 * logbook (BOOK\LOG.ADI) newest first, a screen at a time, with the winning
 * revision of each contact and never a deleted one. Later steps add search,
 * edit/delete (through qso_save/qso_del), export and import. The log is only
 * read here; nothing keys, tunes or transmits. */
#include <string.h>

#include "app_kit.h"
#include "kit_page.h"
#include "lang.h"
#include "log_card.h"
#include "log_ui.h"
#include "remote.h"
#include "str_id.h"

static int cmd_log(int argc, char **argv)
{
    struct log_snap s;

    if (argc) {
        if (!strcmp(argv[0], "rescan")) {
            log_rescan();
            say("LOG: reading the log again\n");
            return CMD_OK;
        }
        return CMD_USAGE;
    }
    log_snap_get(&s);
    say("LOG: %s; %lu contacts%s; showing %lu-%lu\n",
        s.state == LGB_READY     ? "ready"
        : s.state == LGB_READING ? "reading"
        : s.state == LGB_NOLOG   ? "no log"
        : s.state == LGB_NOMEM   ? "no memory"
                                 : "error",
        (unsigned long)s.total, s.truncated ? " (+more)" : "",
        (unsigned long)(s.total ? s.top + 1 : 0), (unsigned long)(s.top + s.n));
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "log", "[rescan]", 0, "LOG: the one logbook, newest first (receive only)", cmd_log },
};

static const struct kit_page page = {
    .title = STR_NAV_DIGI_LOG,
    .build = log_ui_build,
    .update = log_ui_update,
    .closed = log_ui_closed,
    .main_dial = log_ui_main,
    .back = log_ui_back,
};

const struct app_def app_def = {
    .name = "LOG",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .card_ready = log_start,
    .card_poll = log_poll,
    .leaving = log_leaving,
    .shell = &kit_page_shell,
    .page = &page,
};

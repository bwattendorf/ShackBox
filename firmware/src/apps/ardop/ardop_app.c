/* ARDOP.BIN: MENU > DIGITAL > ARDOP, ShackBox's page (app/ardop_ui.c) as a
 * card app on the kit's page (apps/kit/kit_page.h, docs/APP_PLATFORM.md):
 * one ARQ session of the operator's own (app/ardop.h).
 *
 * Transmit is as it was in ShackBox and nowhere else: app/ardop_tx.c on the
 * shared path (app/gen_tx.h), armed only by CONNECT, a touch, Transmit OFF
 * refused first, locked until its bench check.
 *
 * EXIT with a session on: it is ended in order, the DISC and the CW ID on
 * the air first (47 CFR 97.119), then ShackBox starts. */
#include "app_kit.h"
#include "ardop.h"
#include "ardop_ui.h"
#include "gen_tx.h"
#include "kit_page.h"
#include "lang.h"
#include "remote.h"

static const struct remote_command commands[] = {
    { "ardop", "", 0, "ARDOP: the session, the frames, the ID, the 240-an-hour limit, the stack", ardop_cmd },
    { "gen_tx", "[unlock|lock MODE]", 0, "the shared transmit path: its modes' bench locks (unlock: USB only, not saved)", gen_tx_cmd },
};

static const struct kit_page page = {
    .title = STR_MENU_ARDOP,
    .build = ardop_ui_build,
    .update = ardop_ui_update,
    .closed = ardop_ui_closed,
};

/* the remote task, going back: until the session has ended (the console's
 * "exit" leaves the page open: ended here) */
static int busy(void)
{
    static int asked;

    if (!asked) {
        asked = 1;
        ardop_close();
    }
    return ardop_busy();
}

const struct app_def app_def = {
    .name = "ARDOP",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .leaving = ardop_abort,             /* nothing more on the air */
    .card_busy = busy,
    .busy_ms = ARDOP_CLOSE_MS + 3000,
    .keep_tune = 1,
    .shell = &kit_page_shell,
    .page = &page,
};

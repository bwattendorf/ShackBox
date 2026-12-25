/* MESSAGES.BIN: the ARRL radiogram and the ICS-213 General Message, as a
 * card app on the kit's page (apps/kit/kit_page.h, docs/APP_PLATFORM.md).
 * It writes forms to \SHACKBOX\MESSAGES as plain text; it never sends, and
 * nothing here can enable transmit (tests/test_messages.c). EXIT returns
 * to ShackBox where it was. The forms are the library's
 * (shackbox_traffic.h); the screen is messages_ui.c. */
#include "app_kit.h"
#include "kit_page.h"
#include "lang.h"
#include "messages_ui.h"
#include "msg_store.h"
#include "remote.h"
#include "str_id.h"

static int cmd_msg(int argc, char **argv)
{
    if (argc)
        return CMD_USAGE;
    say("MESSAGES: %s, %d saved, next MSG%05u; it writes forms to the card, nothing is sent\n",
        msg_store_card() ? "card ready" : "no card", msg_store_count(), msg_store_next_num());
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "msg", "", 0, "MESSAGES: the saved forms and the card state (nothing is sent)", cmd_msg },
};

static const struct kit_page page = {
    .title = STR_NAV_DIGI_MESSAGES,
    .build = msg_ui_build,
    .update = msg_ui_update,
    .closed = msg_ui_closed,
    .multi = msg_ui_multi,
    .back = msg_ui_back,
};

const struct app_def app_def = {
    .name = "MESSAGES",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .card_ready = msg_store_ready,
    .card_poll = msg_store_poll,
    .page_name = msg_ui_page_name,
    .shell = &kit_page_shell,
    .page = &page,
};

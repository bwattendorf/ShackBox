/* POCSAG.BIN: pager messages (POCSAG) received, ShackBox's page (pocsag_ui.c) as a card app
 * on the kit's page (apps/kit/kit_page.h, docs/APP_PLATFORM.md). Its choices
 * are ShackBox's settings, as they were; what is heard goes to the card's
 * POCSAG folder. EXIT puts the radio back where ShackBox had it.
 *
 * Receive only: while the page listens every keying is refused (apps/kit/
 * kit_disc.h). */
#include "pocsag_rx.h"
#include "pocsag_ui.h"
#include "app_kit.h"
#include "kit_disc.h"
#include "kit_page.h"
#include "lang.h"
#include "log.h"
#include "remote.h"

#undef LOG_TAG
#define LOG_TAG "pocsag"

static int cmd_pocsag(int argc, char **argv)
{
    struct pocsag_rx_status s;

    (void)argv;
    if (argc)
        return CMD_USAGE;
    pocsag_rx_status(&s);
    say("POCSAG: %s, %d kept, SAVE %s; %lu records written, %lu not\n",
        s.no_mem ? "no memory" : s.bad ? "refused" : s.run ? "running" : "off", s.n, s.save ? "on" : "off",
        (unsigned long)s.written, (unsigned long)s.card_lost);
    say("  %lu samples, %lu + %lu lost; %lu us of work a second; %lu bytes of the decoder's stack never used\n",
        (unsigned long)s.samples, (unsigned long)s.lost, (unsigned long)kit_disc_lost(), (unsigned long)s.us_per_s,
        (unsigned long)s.stack_free);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "pocsag", "", 0, "POCSAG: the decoder's state (receive only)", cmd_pocsag },
};

static void start(void)
{
    if (kit_disc_start())
        LOGE("no room for the discriminator's task");
}

static const struct kit_page page = {
    .title = STR_NAV_DIGI_POCSAG,
    .build = pocsag_ui_build,
    .update = pocsag_ui_update,
    .closed = pocsag_ui_closed,          /* the radio back, then the listener let go */
    .multi = pocsag_ui_dial,
    .back = pocsag_ui_back,              /* the reader first */
};

const struct app_def app_def = {
    .name = "POCSAG",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .card_poll = pocsag_rx_poll,
    .card_busy = pocsag_rx_busy,
    .shell = &kit_page_shell,
    .page = &page,
};

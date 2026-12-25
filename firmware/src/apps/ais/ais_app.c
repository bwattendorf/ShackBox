/* AIS.BIN: ships by AIS received, ShackBox's page (ais_ui.c) as a card app
 * on the kit's page (apps/kit/kit_page.h, docs/APP_PLATFORM.md). Its choices
 * are ShackBox's settings, as they were; what is heard goes to the card's
 * AIS folder. EXIT puts the radio back where ShackBox had it.
 *
 * Receive only: while the page listens every keying is refused (apps/kit/
 * kit_disc.h). */
#include "ais_rx.h"
#include "ais_ui.h"
#include "app_kit.h"
#include "kit_disc.h"
#include "kit_page.h"
#include "lang.h"
#include "log.h"
#include "remote.h"

#undef LOG_TAG
#define LOG_TAG "ais"

static int cmd_ais(int argc, char **argv)
{
    struct ais_rx_status s;

    (void)argv;
    if (argc)
        return CMD_USAGE;
    ais_rx_status(&s);
    say("AIS: %s, %d kept, SAVE %s; %lu records written, %lu not\n",
        s.no_mem ? "no memory" : s.bad ? "refused" : s.run ? "running" : "off", s.n, s.save ? "on" : "off",
        (unsigned long)s.written, (unsigned long)s.card_lost);
    say("  %lu samples, %lu + %lu lost; %lu us of work a second; %lu bytes of the decoder's stack never used\n",
        (unsigned long)s.samples, (unsigned long)s.lost, (unsigned long)kit_disc_lost(), (unsigned long)s.us_per_s,
        (unsigned long)s.stack_free);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "ais", "", 0, "AIS: the decoder's state (receive only)", cmd_ais },
};

static void start(void)
{
    if (kit_disc_start())
        LOGE("no room for the discriminator's task");
}

static const struct kit_page page = {
    .title = STR_NAV_DIGI_AIS,
    .build = ais_ui_build,
    .update = ais_ui_update,
    .closed = ais_ui_closed,          /* the radio back, then the listener let go */
    .multi = ais_ui_dial,
    .back = ais_ui_back,              /* the reader first */
};

const struct app_def app_def = {
    .name = "AIS",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .card_poll = ais_rx_poll,
    .card_busy = ais_rx_busy,
    .shell = &kit_page_shell,
    .page = &page,
};

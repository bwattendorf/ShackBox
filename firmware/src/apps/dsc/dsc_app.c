/* DSC.BIN: marine Digital Selective Calling receive, ShackBox's page
 * (dsc_ui.c) as a card app on the kit's page (apps/kit/kit_page.h,
 * docs/APP_PLATFORM.md). The calls go to the card's DSC folder. EXIT
 * leaves the radio where ShackBox had it, as the page did. Receive only:
 * nothing here keys or transmits. */
#include "app_kit.h"
#include "dsc_rx.h"
#include "dsc_ui.h"
#include "kit_page.h"
#include "lang.h"
#include "remote.h"

static int cmd_dsc(int argc, char **argv)
{
    struct dsc_rx_status s;

    if (argc)
        return CMD_USAGE;
    dsc_rx_status(&s);
    say("DSC: %s, channel %s, %d calls kept, SAVE %s; %lu records written, %lu not\n",
        s.no_mem ? "no memory" : s.bad ? "refused" : s.run ? (s.phased ? "in step" : "hunting") : "off",
        s.channel == SBX_DSC_VHF ? "VHF" : "MF/HF", s.n, s.save ? "on" : "off", (unsigned long)s.written,
        (unsigned long)s.card_lost);
    say("  AFC %d Hz, %d phasing locks, %d decoded; lost %lu audio samples; nothing is sent\n", s.afc, s.syncs,
        s.calls, (unsigned long)s.lost);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "dsc", "", 0, "DSC: the decoder's state and the calls kept (receive only)", cmd_dsc },
};

static const struct kit_page page = {
    .title = STR_MENU_DSC,
    .build = dsc_ui_build,
    .update = dsc_ui_update,
    .closed = dsc_ui_closed,
    .multi = dsc_ui_dial,               /* the call picked */
    .back = dsc_ui_back,                /* the reader first */
};

const struct app_def app_def = {
    .name = "DSC",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .card_poll = dsc_rx_poll,
    .card_busy = dsc_rx_busy,
    .shell = &kit_page_shell,
    .page = &page,
};

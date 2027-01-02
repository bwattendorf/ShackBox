/* NAVTEX.BIN: NAVTEX receive (518, 490 and 4209.5 kHz), ShackBox's page
 * (navtex_ui.c) as a card app on the kit's page (apps/kit/kit_page.h,
 * docs/APP_PLATFORM.md). Its filter, AUTO SAVE and centre are ShackBox's
 * settings, as they were; its messages go to the card's NAVTEX folder.
 * ShackBox comes back where it was, not on a NAVTEX channel (#255).
 *
 * Arguments (lib/launch.h): none of its own; a frequency given is tuned by
 * the kit. Receive only: nothing here keys or transmits. */
#include "app_kit.h"
#include "dig_app.h"
#include "kit_page.h"
#include "lang.h"
#include "navtex_rx.h"
#include "navtex_ui.h"
#include "remote.h"

static int cmd_navtex(int argc, char **argv)
{
    struct navtex_rx_status n;
    struct dig_rx_status s;

    if (argc)
        return CMD_USAGE;
    navtex_rx_status(&n);
    dig_rx_status(&s);
    say("NAVTEX: %s%s, AFC %s%d Hz; %d messages, %d repeats not kept; AUTO SAVE %s\n",
        s.mode == DIG_OFF ? "off" : s.bad ? "refused" : s.signal ? "in step" : "hunting",
        s.navtex & SBX_NAVTEX_REVERSED ? ", tones reversed" : "", s.afc < 0 ? "" : "+", s.afc, n.n, n.repeats, n.autosave ? "on" : "off");
    say("  %s%slost %lu audio samples; %lu bytes of the decoder's stack never used; nothing is sent\n", n.note,
        n.note[0] ? "; " : "", (unsigned long)s.lost, (unsigned long)s.stack_free);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "navtex", "", 0, "NAVTEX: the decoder's state and the messages kept (receive only)", cmd_navtex },
};

static int card_busy(void)
{
    struct navtex_rx_status n;

    navtex_rx_status(&n);
    return n.busy;                      /* a message still on its way to the card */
}

static void start(void)
{
    dig_app_start();
}

static const struct kit_page page = {
    .title = STR_MENU_NAVTEX,
    .build = navtex_ui_build,
    .update = navtex_ui_update,
    .closed = navtex_ui_closed,
    .multi = navtex_ui_dial,            /* the list in MSGS, else the centre */
    .tune = &kit_tune_knob,
    .back = navtex_ui_back,             /* the messages or the filter first */
};

const struct app_def app_def = {
    .name = "NAVTEX",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .card_poll = navtex_rx_poll,
    .card_busy = card_busy,
    .keep_tune = 0,                     /* as WWV, WEFAX and ALE: back where ShackBox was */
    .shell = &kit_page_shell,
    .page = &page,
};

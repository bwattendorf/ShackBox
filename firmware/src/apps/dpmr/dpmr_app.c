/* DPMR.BIN: dPMR calls received, ShackBox's page (dpmr_ui.c) as a card app
 * on the kit's page (apps/kit/kit_page.h, docs/APP_PLATFORM.md). Voice,
 * polarity and channel are ShackBox's settings, as they were; the calls
 * heard are kept in RAM only. EXIT puts the radio back.
 *
 * Receive only: while the page listens every keying is refused (apps/kit/
 * kit_disc.h). The voice goes through the AMBE+2 decoder (kit_voice.h):
 * never heard from a real dPMR radio. */
#include "dpmr_rx.h"
#include "dpmr_ui.h"
#include "app_kit.h"
#include "kit_disc.h"
#include "kit_page.h"
#include "kit_voice.h"
#include "lang.h"
#include "log.h"
#include "remote.h"

#undef LOG_TAG
#define LOG_TAG "dpmr"

static int cmd_dpmr(int argc, char **argv)
{
    struct dpmr_rx_status s;
    struct kit_voice_stats v;

    (void)argv;
    if (argc)
        return CMD_USAGE;
    dpmr_rx_status(&s);
    kit_voice_stats(&v);
    say("dPMR: %s, %d calls kept; %lu headers, %lu frames, %lu CCH bad\n", s.on ? "listening" : "off", s.n,
        (unsigned long)s.counts.headers, (unsigned long)s.counts.frames, (unsigned long)s.counts.cch_bad);
    say("  %lu samples, %lu lost; voice %s, %lu frames played, the longest %lu us; %lu bytes of the task's stack never used\n",
        (unsigned long)s.samples, (unsigned long)kit_disc_lost(), s.voice_on ? "on" : "off", (unsigned long)v.frames,
        (unsigned long)v.max_us, (unsigned long)kit_disc_stack_free());
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "dpmr", "", 0, "dPMR: the decoder's state (receive only)", cmd_dpmr },
};

static void start(void)
{
    kit_voice_start();
    if (kit_disc_start())
        LOGE("no room for the discriminator's task");
}

static const struct kit_page page = {
    .title = STR_MENU_DPMR,
    .build = dpmr_ui_build,
    .update = dpmr_ui_update,
    .closed = dpmr_ui_closed,           /* the radio back, then the listener let go */
};

const struct app_def app_def = {
    .name = "DPMR",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .radio_poll = kit_voice_poll,
    .shell = &kit_page_shell,
    .page = &page,
};

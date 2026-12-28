/* HELL.BIN: Hellschreiber receive and its transmit line, ShackBox's page
 * (app/hell_ui.c) as a card app on the kit's page (apps/kit/kit_page.h,
 * docs/APP_PLATFORM.md). Its tone, mode, contrast and AUTO are ShackBox's
 * settings, as they were.
 *
 * Transmit is as it was in ShackBox and nowhere else: a typed line on the
 * shared path (app/gen_tx.h), FSK Hell by app/hell_tx.c and Feld Hell by
 * app/feld_tx.c, asked of tx_guard, Transmit OFF refused first, each
 * locked until its bench check. apps/kit/kit_tx.c sends FSK Hell's tones. */
#include "app_kit.h"
#include "feld_tx.h"
#include "gen_tx.h"
#include "hell_rx.h"
#include "hell_tx.h"
#include "hell_ui.h"
#include "kit_page.h"
#include "kit_tx.h"
#include "lang.h"
#include "log.h"
#include "remote.h"

#undef LOG_TAG
#define LOG_TAG "hellapp"

static int cmd_hell(int argc, char **argv)
{
    static const char *const name[] = { "off", "Feld Hell", "FSK Hell", "FSK Hell, ink high" };
    struct hell_rx_status s;
    struct kit_tx_stats t;

    (void)argv;
    if (argc)
        return CMD_USAGE;
    hell_rx_status(&s);
    kit_tx_stats(&t);
    say("HELL: %s, tone %d Hz: %s; clock %s%d ppm%s\n", name[s.mode & 3], s.tone,
        s.no_mem ? "no room" : s.bad ? "refused" : s.signal ? "a signal" : "no signal",
        s.clock_ppm < 0 ? "" : "+", s.clock_ppm,
        s.locked ? ", AUTO following" : "");
    say("  lost %lu audio samples, %lu columns; %lu bytes of the receiver's stack never used\n",
        (unsigned long)s.lost, (unsigned long)s.cols_lost, (unsigned long)s.stack_free);
    say("  transmit signal: %lu samples sent, %lu lost, %lu bytes of its stack never used\n", (unsigned long)t.out,
        (unsigned long)t.lost, (unsigned long)t.stack_free);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "hell", "", 0, "HELL: the receiver's state", cmd_hell },
    { "gen_tx", "[unlock|lock MODE]", 0, "the shared transmit path: its modes' bench locks (unlock: USB only, not saved)", gen_tx_cmd },
};

static void start(void)
{
    if (kit_tx_start())
        LOGE("no room for the transmit signal's task");
}

/* another task's: the page is not touched, only a line on the air ended */
static void leaving(void)
{
    hell_tx_stop();
    feld_tx_stop();
}

static const struct kit_page page = {
    .title = STR_MENU_HELL,
    .build = hell_ui_build,
    .update = hell_ui_update,
    .closed = hell_ui_closed,           /* a line on the air ended too */
    .multi = hell_ui_dial,              /* the tone, 10 Hz a step */
    .tune = &kit_tune_hell,
};

const struct app_def app_def = {
    .name = "HELL",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .radio_poll = kit_tx_poll,
    .leaving = leaving,
    .keep_tune = 1,
    .shell = &kit_page_shell,
    .page = &page,
};

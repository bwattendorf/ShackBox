/* SSTV.BIN: slow-scan TV pictures received, kept on the card and sent,
 * ShackBox's page (app/sstv_ui.c) as a card app on the kit's page
 * (apps/kit/kit_page.h, docs/APP_PLATFORM.md). AUTO SAVE is ShackBox's
 * setting, as it was; the pictures go to the card's SSTV folder.
 *
 * Transmit is as it was in ShackBox and nowhere else: one picture a press
 * of SEND (app/sstv_tx.c) on the shared path (app/gen_tx.h), asked of
 * tx_guard, locked until its bench check. apps/kit/kit_tx.c sends its
 * tones. */
#include "app_kit.h"
#include "dig_cfg.h"
#include "gen_tx.h"
#include "kit_page.h"
#include "kit_tx.h"
#include "lang.h"
#include "log.h"
#include "remote.h"
#include "sstv_pd.h"
#include "sstv_rx.h"
#include "sstv_tx.h"
#include "sstv_ui.h"

#undef LOG_TAG
#define LOG_TAG "sstvapp"

static int cmd_sstv(int argc, char **argv)
{
    static const char *const state[] = { "waiting", "receiving", "a picture", "lost it", "a file shown" };
    struct sstv_status s;
    struct kit_tx_stats t;

    (void)argv;
    if (argc)
        return CMD_USAGE;
    sstv_rx_status(&s);
    kit_tx_stats(&t);
    say("SSTV: %s%s%s%s%s%s, line %d of %d, level -%d.%d dB; AUTO SAVE %s\n", s.no_mem ? "no room; " : "",
        s.state >= 0 && s.state <= SSTV_S_FILE ? state[s.state] : "?", s.signal & SSTV_PD_JOINED ? ", joined late" : "",
        s.signal & SSTV_PD_RESUMED ? ", back after a fade" : "", s.state == SSTV_S_RX && s.signal & SSTV_PD_GONE ? ", no signal" : "",
        s.saved ? " (saved)" : "", s.line, s.rows,
        s.level10 / 10, s.level10 % 10, sstv_rx_auto_on() ? "on" : "off");
    say("  %d pictures on the card; %s%slost %lu audio samples; %lu bytes of the decoder's stack never used\n", s.n,
        s.note, s.note[0] ? "; " : "", (unsigned long)s.lost, (unsigned long)s.stack_free);
    say("  transmit signal: %lu samples sent, %lu lost, %lu bytes of its stack never used\n", (unsigned long)t.out,
        (unsigned long)t.lost, (unsigned long)t.stack_free);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "sstv", "", 0, "SSTV: the decoder's state and the pictures kept", cmd_sstv },
    { "gen_tx", "[unlock|lock MODE]", 0, "the shared transmit path: its modes' bench locks (unlock: USB only, not saved)", gen_tx_cmd },
};

static void start(void)
{
    if (kit_tx_start())
        LOGE("no room for the transmit signal's task");
}

static int card_busy(void)
{
    struct sstv_status s;

    sstv_rx_status(&s);
    return s.busy;                      /* a picture still on its way to the card */
}

static const struct kit_page page = {
    .title = STR_MENU_SSTV,
    .build = sstv_ui_build,
    .update = sstv_ui_update,
    .closed = sstv_ui_closed,
    .multi = sstv_ui_dial,              /* the saved pictures, or SEND's mode */
    .tune = &kit_tune_sstv,
    .back = sstv_ui_back,               /* the saved pictures first */
};

const struct app_def app_def = {
    .name = "SSTV",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .radio_poll = kit_tx_poll,
    .card_poll = sstv_rx_poll,
    .card_busy = card_busy,
    .leaving = sstv_tx_stop,            /* a picture on the air ended */
    .keep_tune = 1,
    .shell = &kit_page_shell,
    .page = &page,
};

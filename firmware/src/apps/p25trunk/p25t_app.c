/* P25TRUNK.BIN: a receive-only P25 Phase 1 trunk follower, ShackBox's page
 * (p25t_ui.c) as a card app on the kit's page (apps/kit/kit_page.h,
 * docs/APP_PLATFORM.md). It parks on a control channel from the operator's
 * \SHACKBOX\CONFIG\TRUNK.CSV, reads its trunking messages off the 12.5 kHz
 * discriminator, follows the chosen talk groups to their voice channel and
 * back, shows the system and who is talking, skips encrypted calls and
 * refuses the cellular bands and anything the receiver cannot reach. EXIT
 * puts the radio back where ShackBox had it.
 *
 * RECEIVE ONLY: while the page listens every keying is refused (apps/kit/
 * kit_disc.h, tx_guard TXG_RX_PAGE); nothing here keys or transmits. The
 * decoded P25 voice (the radio's own receiver) and Phase 2 (TDMA) call
 * following are a bench step; this build shows the system and activity. */
#include "app_kit.h"
#include "kit_disc.h"
#include "kit_page.h"
#include "lang.h"
#include "p25t_run.h"
#include "p25t_ui.h"
#include "remote.h"
#include "sd_paths.h"

static int cmd_p25t(int argc, char **argv)
{
    struct p25t_view v;
    struct p25t_summary s;
    static const char *const state[] = { "idle", "hunting", "control", "call", "hang" };

    (void)argv;
    if (argc)
        return CMD_USAGE;
    p25t_run_view(&v);
    p25t_run_summary(&s);
    say("P25 trunk: %s %s%s; %s, CC %lu.%04lu Hz, NAC %03X\n", TRUNK_FILE, s.found ? "read" : "not found",
        v.listening ? ", listening" : "", state[v.st.state < 5 ? v.st.state : 0],
        (unsigned long)(v.st.cc_hz / 1000000u), (unsigned long)(v.st.cc_hz % 1000000u / 100u), v.st.nac);
    say("  %d control channels, %d talk groups (%d bad lines), %d names; unlisted %s; %d locked, hold %u\n", s.n_cc,
        s.n_tg, s.bad, s.n_names, s.unlisted ? "on" : "off", v.n_lock, v.hold_tg);
    say("  TSBK %lu ok %lu bad, %lu calls, %lu encrypted skipped, %lu refused; %lu samples, %lu lost; nothing is sent\n",
        (unsigned long)v.st.tsbk_ok, (unsigned long)v.st.tsbk_bad, (unsigned long)v.st.calls,
        (unsigned long)v.st.encrypted, (unsigned long)v.refused, (unsigned long)v.samples, (unsigned long)v.lost);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "p25t", "", 0, "P25 trunk: the follower's state and counters (receive only)", cmd_p25t },
};

static void start(void)
{
    p25t_run_start();                   /* the discriminator task */
}

static const struct kit_page page = {
    .title = STR_NAV_DIGI_P25TRUNK,
    .build = p25t_ui_build,
    .update = p25t_ui_update,
    .closed = p25t_ui_closed,           /* the radio back, then the listener let go */
};

const struct app_def app_def = {
    .name = "P25TRUNK",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .card_ready = p25t_run_card_ready,
    .card_poll = p25t_run_card_poll,
    .leaving = p25t_run_leaving,
    .shell = &kit_page_shell,
    .page = &page,
};

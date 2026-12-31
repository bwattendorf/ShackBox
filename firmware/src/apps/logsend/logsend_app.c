/* LOGSEND.BIN: LOG SEND, the LoTW certificates and the sending of the log, as
 * a card app on the kit's page (apps/kit/kit_page.h, docs/APP_PLATFORM.md).
 * It lists the certificates sealed on the card (cert_store), loads a new one
 * from the web page or the card (cert_recv, crates/tq8), its private key
 * sealed under the passphrase the ham typed on the radio, and signs and sends
 * the log's contacts to LoTW (logsend_run.c) when the operator has switched
 * that ON and touches SEND: never by itself. So it does with QRZ, eQSL, Club
 * Log, HamQTH and Wavelog, a contact a request (logsend_rec.c), with the
 * owner's own logins, sealed on the card as the certificates' keys are.
 *
 * Nothing here keys, transmits, asks gen_tx or tunes the radio. A passphrase
 * is typed on the radio and never leaves it (docs/LOGGING_DESIGN.md B5.7).
 *
 * Wi-Fi: the kit's own (kit_wifi.h), for the module's random numbers that
 * seal a key (kit_random.h), for the web page that takes a certificate's
 * file, and for the one connection at a time to LoTW or another log service
 * (logsend_net.c).
 *
 * Arguments (lib/launch.h): none. */
#include "app_kit.h"
#include "kit_page.h"
#include "kit_wifi.h"
#include "lang.h"
#include "logsend_job.h"
#include "logsend_run.h"
#include "logsend_ui.h"
#include "remote.h"

static int cmd_logsend(int argc, char **argv)
{
    char line[160];

#if SIM
    /* simulator only: drive the deeper LOAD screens for the screenshots.
     * Never built into a radio image (it would inject a made-up certificate). */
    if (argc == 2 && same_text(argv[0], "demo")) {
        char c0 = argv[1][0];
        int kind = c0 == 'b' ? 1 : c0 == 'c' ? 2 : c0 == 'w' ? 3 : c0 == 'l' ? 4 :
                   c0 == 's' ? 5 : c0 == 'h' ? 6 : c0 == 'f' ? 7 : c0 == 'd' ? 8 : c0 == 'r' ? 9 :
                   c0 == 'q' ? 10 : c0 == 'p' ? 11 : c0 == 'v' ? 12 : c0 == 'x' ? 13 : c0 == 'm' ? 14 :
                   c0 == 'n' ? 15 : c0 == 'o' ? 16 : c0 == 'u' ? 17 :
                   c0 == 'k' ? 18 : c0 == 'y' ? 19 : c0 == 'i' ? 20 : c0 == 'j' ? 21 : c0 == 'z' ? 22 :
                   c0 == 'a' ? 23 : c0 == 'e' ? 24 : c0 == 't' ? 25 : c0 == 'g' ? 26 :
                   c0 >= '0' && c0 <= '9' ? 30 + c0 - '0' : 0;
        logsend_ui_demo(kind);
        return CMD_OK;
    }
#endif
    /* at the radio's own cable only: nobody on the network makes it connect */
    if (argc == 1 && same_text(argv[0], "link")) {
        int r = remote_local() ? logsend_ui_link() : 0;

        say("%s\n", !remote_local() ? "logsend link: over USB only" : r == -2 ?
            "logsend link: not tried: no Wi-Fi network, or the time is not known" : r ?
            "logsend link: not now: LOG SEND must show its first page or SEND, and nothing be at work" :
            "asked for: connects to LoTW, checks the server, sends nothing. The answer: \"logsend\", and the log");
        return CMD_OK;
    }
    if (argc)
        return CMD_USAGE;
    logsend_ui_status(line, sizeof line);
    say("%s\n", line);
    if (ls_run_link_line()[0])
        say("CHECK LINK: %s\n", ls_run_link_line());
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "logsend", "[link]", 0, "LOG SEND: how many certificates are loaded, and if sending is ON; \"link\" (USB only): is LoTW's server checked? Nothing is sent", cmd_logsend },
    { "wifi", "", 0, "Wi-Fi's state (set it in ShackBox)", kit_wifi_cmd },
};

static const struct kit_page page = {
    .title = STR_NAV_DIGI_LOGSEND,
    .build = logsend_ui_build,
    .update = logsend_ui_update,
    .closed = logsend_ui_closed,
    .back = logsend_ui_back,            /* EXIT steps back through the load screens first */
};

static void start(void)
{
    kit_wifi_start();
    ls_job_init();
}

/* going back, "boot", "restart": the secrets first, then the module */
static void leaving(void)
{
    logsend_ui_forget();
    kit_wifi_leave();
}

static void switching_off(void)
{
    logsend_ui_forget();
    kit_wifi_off();
}

const struct app_def app_def = {
    .name = "LOGSEND",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .keep_tune = 0,                     /* it never tunes */
    .start = start,
    .card_ready = kit_wifi_card,
    .card_poll = logsend_ui_card_poll,
    .card_busy = logsend_ui_busy,       /* the sums over: 5 to 7 s, so KIT_BUSY_MS does */
    .leaving = leaving,
    .switching_off = switching_off,
    .shell = &kit_page_shell,
    .page = &page,
};

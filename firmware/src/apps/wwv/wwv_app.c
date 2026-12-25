/* WWV.BIN: WWV/WWVH time-signal receive (2.5/5/10/15/20/25 MHz AM),
 * ShackBox's page (wwv_ui.c) as a card app on the kit's page
 * (apps/kit/kit_page.h, docs/APP_PLATFORM.md). It decodes the NIST 100 Hz
 * time code and SHOWS the UTC date, time, DST and leap flags and
 * confidence, so the operator can check or set the radio's clock with no
 * GPS and no Wi-Fi. It never changes the clock itself.
 *
 * Arguments (lib/launch.h): none of its own. Receive only: nothing here
 * keys or transmits, and there is no transmit code to key (the kit's path,
 * tx_guard, holds anyway). EXIT leaves the radio where ShackBox had it. */
#include "app_kit.h"
#include "kit_page.h"
#include "lang.h"
#include "remote.h"
#include "wwv_rx.h"
#include "wwv_ui.h"

static int cmd_wwv(int argc, char **argv)
{
    struct wwv_rx_status s;

    (void)argv;
    if (argc)
        return CMD_USAGE;
    wwv_rx_status(&s);
    say("WWV: %s, state %s%s%s; %lu frames, %lu samples, %lu lost; nothing is sent\n",
        !s.running ? "off" : s.bad ? "rate refused" : "running", s.state & SBX_WWV_SIGNAL ? "signal " : "",
        s.state & SBX_WWV_LOCKED ? "locked " : "", s.state & SBX_WWV_SYNCED ? "synced" : "",
        (unsigned long)s.frames, (unsigned long)s.pushed, (unsigned long)s.lost);
    if (s.have)
        say("  last: %04u-%02u-%02u %02u:%02u UTC, conf %u, agree %u, DST %s, leap %s\n", s.last.year, s.last.month,
            s.last.day, s.last.hour, s.last.minute, s.last.confidence, s.last.agree, s.last.dst2 ? "on" : "off",
            s.last.leap_warning ? "coming" : "no");
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "wwv", "", 0, "WWV: the time-code decoder's state and the last frame (receive only)", cmd_wwv },
};

static const struct kit_page page = {
    .title = STR_NAV_DIGI_WWV,
    .build = wwv_ui_build,
    .update = wwv_ui_update,
    .closed = wwv_ui_closed,
    .main_dial = wwv_ui_dial,           /* fine tune */
    .multi = wwv_ui_multi,              /* step through the WWV frequencies */
};

const struct app_def app_def = {
    .name = "WWV",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .keep_tune = 0,                     /* back to where ShackBox was, not the WWV frequency */
    .shell = &kit_page_shell,
    .page = &page,
};

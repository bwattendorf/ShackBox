/* CUBESAT.BIN: 1200 bit/s BPSK satellite telemetry receive, ShackBox's page
 * (cubesat_ui.c) as a card app on the kit's page (apps/kit/kit_page.h,
 * docs/APP_PLATFORM.md). The main receiver's SSB audio (16 kHz, the kit's
 * feed) is decoded by shackbox-modes' crates/bpsk1200
 * (include/shackbox_bpsk1200.h); AX.25 frames with a good FCS are shown as
 * TNC2 text and, while SAVE is on, appended to \SHACKBOX\LOGS\CUBESAT.TXT.
 * SATS picks a satellite from \IC-705\SAT\SATS.TXT and tunes the dial in
 * USB so the carrier sits at the audio centre.
 *
 * Arguments (lib/launch.h): none of its own; a frequency given is tuned by
 * the kit. Receive only: nothing here keys or transmits, and
 * tests/test_cubesat.c has no transmit code to test. */
#include "app_kit.h"
#include "cubesat_rx.h"
#include "cubesat_ui.h"
#include "kit_page.h"
#include "lang.h"
#include "remote.h"

static int cmd_cubesat(int argc, char **argv)
{
    struct cubesat_status s;
    struct cube_frame f;

    (void)argv;
    if (argc)
        return CMD_USAGE;
    cubesat_rx_status(&s);
    say("CUBESAT: %s, %s%ld.%ld Hz; centre %d Hz, %s, loop %d Hz; frames %lu, dropped %lu, locks %lu\n",
        s.locked ? "locked" : s.run ? "hunting" : "off", s.offset_dhz < 0 ? "-" : "+",
        (long)((s.offset_dhz < 0 ? -s.offset_dhz : s.offset_dhz) / 10), (long)((s.offset_dhz < 0 ? -s.offset_dhz : s.offset_dhz) % 10),
        s.centre_hz, s.scrambled ? "G3RUH" : "NRZI", s.loop_bw, (unsigned long)s.counts.frames,
        (unsigned long)s.counts.dropped, (unsigned long)s.counts.locks);
    say("  %d satellite%s, SATS.TXT %s; SAVE %s, %lu written, %lu lost; %lu audio samples lost; nothing is sent\n",
        s.sat_count, s.sat_count == 1 ? "" : "s", s.sats_state == 1 ? "read" : s.sats_state == -2 ? "no card" : "none",
        s.save ? "on" : "off", (unsigned long)s.written, (unsigned long)s.card_lost, (unsigned long)s.lost);
    for (int i = 0; i < s.n && i < 8; i++)
        if (cubesat_rx_frame(i, &f) == 0)
            say("  %lu %s%s%s\n", (unsigned long)f.seq, f.sat[0] ? f.sat : "", f.sat[0] ? " " : "", f.text);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "cubesat", "", 0, "CUBESAT: the decoder's state and the frames heard (receive only)", cmd_cubesat },
};

static void start(void)
{
    cubesat_rx_start();
}

static void leaving(void)
{
    cubesat_rx_stop();
}

static void info(void)
{
    struct cubesat_status s;

    cubesat_rx_status(&s);
    say("CUBESAT: %s; %lu audio samples lost; receive only\n", s.run ? (s.locked ? "locked" : "receiving") : "off",
        (unsigned long)s.lost);
}

static const struct kit_page page = {
    .title = STR_NAV_DIGI_CUBESAT,
    .build = cubesat_ui_build,
    .update = cubesat_ui_update,
    .closed = cubesat_ui_closed,
    .main_dial = cubesat_ui_main,
    .multi = cubesat_ui_multi,
    .push = cubesat_ui_push,
    .back = cubesat_ui_back,
};

const struct app_def app_def = {
    .name = "CUBESAT",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .card_ready = cubesat_rx_card_ready,
    .card_poll = cubesat_rx_card_poll,
    .card_busy = cubesat_rx_card_busy,
    .leaving = leaving,
    .info = info,
    .keep_tune = 1,                     /* ShackBox comes back where this left the radio */
    .shell = &kit_page_shell,
    .page = &page,
};

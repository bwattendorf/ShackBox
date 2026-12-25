/* SELCAL.BIN: aircraft SELCAL (selective calling) alert, ShackBox's page
 * (selcal_ui.c) as a card app on the kit's page (apps/kit/kit_page.h,
 * docs/APP_PLATFORM.md). The alert code and the tone set (SELCAL-16 or
 * SELCAL-32) are read from \SHACKBOX\CONFIG\SELCAL.TXT; the decoder runs
 * on the app's own task (selcal_rx.h).
 *
 * Receive only: nothing here keys the radio, asks gen_tx or tx_guard, or
 * connects anywhere. SELCAL is on the "never transmit" list with ACARS,
 * NAVTEX and AIS. EXIT leaves the radio where it was. */
#include "app_kit.h"
#include "fat.h"
#include "kit_page.h"
#include "kit_radio.h"
#include "lang.h"
#include "lib.h"
#include "remote.h"
#include "sd_paths.h"
#include "selcal_rx.h"
#include "selcal_ui.h"

#define CFG_MAX 2048                    /* SELCAL.TXT read at most this much */

static char cfg[CFG_MAX + 1];
static int cfg_found;                   /* 1 SELCAL.TXT was on the card */

/* a = b, case ignored, for @n bytes */
static int eq_n(const char *a, const char *b, int n)
{
    for (int i = 0; i < n; i++) {
        char x = a[i], y = b[i];

        if (x >= 'a' && x <= 'z')
            x = (char)(x - 32);
        if (y >= 'a' && y <= 'z')
            y = (char)(y - 32);
        if (x != y)
            return 0;
    }
    return 1;
}

/* SELCAL.TXT: tones=16|32 and target=ABCD (four tone designation
 * characters). Unknown lines are ignored; a missing or empty file leaves
 * the defaults (SELCAL-16, no target). The library checks that each
 * character is a tone of the alphabet, so a bad target clears itself. */
static void apply_cfg(const char *text, int len)
{
    int i = 0;

    while (i < len) {
        int j = i;

        while (j < len && text[j] != '\n' && text[j] != '\r')
            j++;
        /* the line is text[i..j) */
        if (j - i >= 6 && eq_n(text + i, "tones=", 6)) {
            if (j - i >= 8 && text[i + 6] == '3' && text[i + 7] == '2')
                selcal_rx_set_tones(32);
            else
                selcal_rx_set_tones(16);
        } else if (j - i >= 11 && eq_n(text + i, "target=", 7)) {
            char code[4];
            int k = i + 7, n = 0;

            while (k < j && n < 4 && text[k] != ' ' && text[k] != '\t')
                code[n++] = text[k++];
            if (n == 4)
                selcal_rx_set_target(code, 1);
            else
                selcal_rx_set_target(0, 0);
        }
        i = j + 1;
    }
}

/* SELCAL.TXT once (the remote task, the card's owner) */
static void read_cfg(void)
{
    uint32_t dir, cl, size;

    cfg_found = 0;
    if (!sdp_find(SDP_CONFIG, SELCAL_FILE, &dir, &cl, &size)) {
        if (size > CFG_MAX)
            size = CFG_MAX;
        if (!fat_load(cl, size, (uint8_t *)cfg, sizeof cfg / 512 * 512)) {
            cfg[size] = 0;
            cfg_found = 1;
            apply_cfg(cfg, (int)size);
        }
    }
}

static void card_ready(void)
{
    read_cfg();
}

static volatile int reread;

static void card_poll(void)
{
    if (reread) {
        reread = 0;
        read_cfg();
    }
}

static void start(void)
{
    selcal_rx_start();
}

static void leaving(void)
{
    selcal_rx_stop();
}

static int cmd_selcal(int argc, char **argv)
{
    struct selcal_rx_status s;

    if (argc >= 1 && same_text(argv[0], "watch")) {
        reread = 1;
        say("SELCAL: " SELCAL_FILE " read again (the card's config folder)\n");
        return CMD_OK;
    }
    if (argc >= 1 && same_text(argv[0], "clear")) {
        selcal_rx_clear();
        say("SELCAL: the heard list cleared\n");
        return CMD_OK;
    }
    if (argc)
        return CMD_USAGE;
    selcal_rx_status(&s);
    say("SELCAL-%d: %s, alert %s; pulses %lu, codes %lu, alerts %lu, %d kept%s\n", s.tones,
        s.run < 0 ? "no audio" : "receiving", s.have_target ? s.target : "none", (unsigned long)s.counts.pulses,
        (unsigned long)s.counts.codes, (unsigned long)s.counts.targets, s.n, cfg_found ? "" : " (no " SELCAL_FILE ")");
    say("  lost %lu audio samples; %lu us of work a second of audio; nothing is sent\n", (unsigned long)s.lost,
        (unsigned long)s.us_per_s);
    for (int i = 0; i < s.n && i < SELCAL_HEARD_N; i++) {
        struct selcal_heard h;

        if (selcal_rx_get(i, &h))
            say("  %s%s\n", h.code, h.is_target ? " (alert)" : "");
    }
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "selcal", "[clear | watch]", 0,
      "SELCAL: the decoder's state and the codes heard; clear; read " SELCAL_FILE " again (receive only)", cmd_selcal },
};

/* MAIN tunes, 100 Hz a step (the aeronautical channel, in AM or USB) */
static void main_dial(int steps)
{
    struct kit_rx rx;

    if (!kit_rx_get(KIT_RX_MAIN, &rx) && rx.up)
        kit_rx_tune(KIT_RX_MAIN, rx.hz + (uint32_t)(steps * 100), KIT_MODE_KEEP);
}

static const struct kit_page page = {
    .title = STR_MENU_SELCAL,
    .build = selcal_ui_build,
    .update = selcal_ui_update,
    .closed = selcal_ui_closed,
    .main_dial = main_dial,
};

const struct app_def app_def = {
    .name = "SELCAL",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .card_ready = card_ready,
    .card_poll = card_poll,
    .leaving = leaving,
    .keep_tune = 1,                     /* ShackBox comes back where this left the radio */
    .shell = &kit_page_shell,
    .page = &page,
};

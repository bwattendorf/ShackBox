/* MORSE.BIN: the Morse trainer and its game (docs/MORSE.md), ShackBox's
 * page (apps/morse/morse_ui.c) as a card app on the kit's page (apps/kit/
 * kit_page.h, docs/APP_PLATFORM.md). Its settings, progress, training files
 * and book mark are the card's MORSE folder, as they were. The side tone is
 * on the speaker only: nothing here keys the radio. */
#include "app_kit.h"
#include "kit_paddle.h"
#include "kit_page.h"
#include "lang.h"
#include "morse_card.h"
#include "morse_play.h"
#include "morse_ui.h"
#include "remote.h"
#include "replay.h"

/* ShackBox's instant replay, which morse_play.c gives way to: not in an app */
int replay_playing(void)
{
    return 0;
}

static int cmd_morse(int argc, char **argv)
{
    const struct morse_play_stats *s = &morse_play_stats;

    (void)argv;
    if (argc)
        return CMD_USAGE;
    say("MORSE: %s; %lu texts played, %lu lost, %lu paddle samples lost; speaker only\n",
        morse_play_practice() ? "practising, the paddle is the trainer's" : "closed", (unsigned long)s->texts,
        (unsigned long)s->texts_lost, (unsigned long)s->contacts_lost);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "morse", "", 0, "MORSE: the trainer's sound and paddle (speaker only)", cmd_morse },
};

static int card_busy(void)
{
    return morse_card_state() == MORSE_C_BUSY;  /* the settings and progress still on their way */
}

static const struct kit_page page = {
    .title = STR_MENU_MORSE,
    .build = morse_ui_build,
    .update = morse_ui_update,
    .closed = morse_ui_closed,          /* saved */
    .multi = morse_ui_dial,             /* SET's value, KOCH's lesson */
    .setup = morse_ui_setup,            /* SET > App Settings > MORSE: its SET tab */
};

const struct app_def app_def = {
    .name = "MORSE",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .radio_tick = kit_paddle_tick,
    .radio_poll = kit_paddle_poll,
    .card_poll = morse_card_poll,
    .card_busy = card_busy,
    .shell = &kit_page_shell,
    .page = &page,
};

/* NETS.BIN: the net finder and calendar as a card app on the kit's page
 * (apps/kit/kit_page.h, docs/APP_PLATFORM.md). It reads the net list from
 * \SHACKBOX\CONFIG\NETS.CSV (crates/netfinder; CSV columns in docs/NETS.md),
 * shows what is on now and next in local time and UTC, filters by day and
 * band, and tunes the main receiver to a net on a touch.
 *
 * Receive only: struct sbx_net has no transmit, power or PTT field, the
 * app links no gen_tx, and joining a net only tunes. An app has no clock
 * of its own, so it starts from ShackBox's UTC in the hand-over and takes
 * the GPS's time once the receiver has it (as the HamClock app does). */
#include "app_kit.h"
#include "gps.h"
#include "kit_page.h"
#include "lang.h"
#include "nets_card.h"
#include "nets_ui.h"
#include "remote.h"
#include "sd_paths.h"
#include "shackbox_netfinder.h"
#include "str_id.h"

static int cmd_nets(int argc, char **argv)
{
    uint32_t added, folded, errors;
    void *w = nets_card_work();

    (void)argv;
    if (argc)
        return CMD_USAGE;
    if (!nets_card_loaded()) {
        say("NETS: reading the card\n");
        return CMD_OK;
    }
    nets_card_counts(&added, &folded, &errors);
    switch (nets_card_file_error()) {
    case NETS_FILE_NO_CARD:
        say("NETS: no card\n");
        break;
    case NETS_FILE_NO_FILE:
        say("NETS: no net list on the card (%s)\n", sdp_file_name(SDF_NETS));
        break;
    case NETS_FILE_NO_MEM:
        say("NETS: out of memory for the list\n");
        break;
    default:
        say("NETS: %d nets (%lu added, %lu folded, %lu rows skipped); UTC %s; nothing is sent\n",
            w ? sbx_net_count(w) : 0, (unsigned long)added, (unsigned long)folded, (unsigned long)errors,
            nets_card_now_utc() ? "known" : "not yet");
        break;
    }
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "nets", "", 0, "NETS: the net list read and the clock (receive only)", cmd_nets },
};

static void start(void)
{
    nets_card_start();                  /* the clock's base from the hand-over */
    gps_init();                         /* its own GPS, as ShackBox's main.c starts it */
}

static const struct kit_page page = {
    .title = STR_NAV_DIGI_NETS,
    .build = nets_ui_build,
    .update = nets_ui_update,
    .closed = nets_ui_closed,
    .multi = nets_ui_multi,
    .back = nets_ui_back,
};

const struct app_def app_def = {
    .name = "NETS",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = start,
    .card_ready = nets_card_ready,
    .keep_tune = 1,                     /* ShackBox comes back where a tune left the radio */
    .shell = &kit_page_shell,
    .page = &page,
};

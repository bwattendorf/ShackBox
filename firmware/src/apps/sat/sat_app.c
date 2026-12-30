/* SAT.BIN: satellite passes, the sky plot and TRACK (the receiver follows
 * the downlink's Doppler), ShackBox's page (sat_ui.c) as a card app on the
 * kit's page (apps/kit/kit_page.h, docs/APP_PLATFORM.md). TLE.TXT and
 * SATS.TXT are read from the card's SAT folder. UPLINK (kit_uplink.h) says
 * where the PTT sends; locked until bench-checked, and without it nothing
 * goes out while the page is open. */
#include "app_kit.h"
#include "kit_page.h"
#include "kit_uplink.h"
#include "lang.h"
#include "sat_trk.h"
#include "sat_ui.h"
#include "remote.h"

static const struct kit_page page = {
    .title = STR_MENU_SAT,
    .build = sat_ui_build,
    .update = sat_ui_update,
    .closed = sat_ui_closed,
    .main_dial = sat_ui_dial,           /* TRACK on: tunes, on top of the Doppler correction */
    .multi = sat_ui_multi,              /* the same, 1 kHz a step */
    .push = sat_trk_centre,
};

static const struct remote_command commands[] = {
    { "uplink", "[unlock|lock]", 0,
      "the satellite uplink's lock; unlock for the bench, 1 % (USB only, not saved, NOT bench-tested) (kit_uplink.c)",
      kit_uplink_cmd },
};

const struct app_def app_def = {
    .name = "SAT",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = kit_uplink_hold,
    .card_poll = sat_file_poll,
    .keep_tune = 1,
    .shell = &kit_page_shell,
    .page = &page,
};

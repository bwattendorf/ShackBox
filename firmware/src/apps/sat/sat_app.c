/* SAT.BIN: satellite passes, the sky plot and TRACK (the receiver follows
 * the downlink's Doppler), ShackBox's page (sat_ui.c) as a card app on the
 * kit's page (apps/kit/kit_page.h, docs/APP_PLATFORM.md). TLE.TXT and
 * SATS.TXT are read from the card's SAT folder. Receive only. */
#include "app_kit.h"
#include "kit_page.h"
#include "lang.h"
#include "sat_trk.h"
#include "sat_ui.h"

static const struct kit_page page = {
    .title = STR_MENU_SAT,
    .build = sat_ui_build,
    .update = sat_ui_update,
    .closed = sat_ui_closed,
};

const struct app_def app_def = {
    .name = "SAT",
    .card_poll = sat_file_poll,
    .keep_tune = 1,
    .shell = &kit_page_shell,
    .page = &page,
};

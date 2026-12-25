/* FOX.BIN: fox hunting, the hound's side, ShackBox's page (fox_ui.c) as a
 * card app on the kit's page (apps/kit/kit_page.h, docs/APP_PLATFORM.md):
 * the S-meter and the scope read where we are, the map, the bearings; the
 * track to the card's FOX folder. RF GAIN stays as the page left it, as it
 * did in ShackBox. Receive only. */
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "fox_card.h"
#include "fox_ui.h"
#include "kit_page.h"
#include "lang.h"

static void card_poll(void)
{
    fox_card_poll(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static const struct kit_page page = {
    .title = STR_MENU_FOX,
    .build = fox_ui_build,
    .update = fox_ui_update,
    .closed = fox_ui_closed,
    .main_dial = fox_ui_dial,           /* the bearing to mark */
    .multi = fox_ui_zoom,               /* the map's range */
};

const struct app_def app_def = {
    .name = "FOX",
    .card_poll = card_poll,
    .card_busy = fox_card_busy,         /* the track's last lines */
    .keep_tune = 1,
    .shell = &kit_page_shell,
    .page = &page,
};

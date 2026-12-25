/* WEATHER.BIN: MENU > DIGITAL > WEATHER, ShackBox's page (wx_ui.c) as a card
 * app on the kit's page (apps/kit/kit_page.h, docs/APP_PLATFORM.md): the
 * weather and space weather over the kit's Wi-Fi (kit_wifi.h), kept in
 * ShackBox's \SHACKBOX\CONFIG\WEATHER.BIN. Wi-Fi and the screen only: it
 * asks nothing of the radio. */
#include "app_kit.h"
#include "cfg_file.h"
#include "kit_page.h"
#include "kit_wifi.h"
#include "lang.h"
#include "remote.h"
#include "wx_ui.h"

static int cmd_weather(int argc, char **argv)
{
    (void)argv;
    if (argc)
        return CMD_USAGE;
    wx_ui_say();
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "weather", "", 0, "WEATHER: Wi-Fi and the last fetch", cmd_weather },
    { "wifi", "", 0, "Wi-Fi's state (set it in ShackBox)", kit_wifi_cmd },
};

static const struct kit_page page = {
    .title = STR_NAV_DIGI_WEATHER,
    .build = wx_ui_build,
    .update = wx_ui_update,
    .closed = wx_ui_closed,             /* a fetch under way closed */
};

const struct app_def app_def = {
    .name = "WEATHER",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = kit_wifi_start,
    .card_ready = kit_wifi_card,
    .card_poll = cfg_file_poll,         /* WEATHER.BIN read and written */
    .leaving = kit_wifi_leave,
    .switching_off = kit_wifi_off,
    .shell = &kit_page_shell,
    .page = &page,
};

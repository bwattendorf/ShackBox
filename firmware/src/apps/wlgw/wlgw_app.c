/* WLGW.BIN: MENU > PACKET > WL GW, ShackBox's page (wlgw_ui.c) as a
 * card app on the kit's page (apps/kit/kit_page.h, docs/APP_PLATFORM.md): the
 * Winlink gateways nearest, from the web over the kit's Wi-Fi or a file on
 * the card. A row tunes the receiver, and ShackBox comes back there.
 * Receive only. */
#include "app_kit.h"
#include "kit_page.h"
#include "kit_station.h"
#include "kit_wifi.h"
#include "lang.h"
#include "remote.h"
#include "wl_run.h"
#include "wlgw_run.h"
#include "wlgw_ui.h"

static const struct remote_command commands[] = {
    { "wifi", "", 0, "Wi-Fi's state (set it in ShackBox)", kit_wifi_cmd },
};

static const struct kit_page page = {
    .title = STR_MENU_WLGW,
    .build = wlgw_ui_build,
    .update = wlgw_ui_update,
    .closed = wlgw_ui_closed,
    .back = wlgw_ui_back,
    .setup = wlgw_ui_setup,             /* SET > App Settings > WL GW */
    .in_setup = wlgw_ui_in_setup,
};

/* the list out of a Winlink message: WINLINK.BIN's (its LIST key), where the
 * mail is */
int wl_body_of(uint32_t num, void (*fn)(const char *text, int n, void *ctx), void *ctx)
{
    (void)num, (void)fn, (void)ctx;
    return WLR_NOT_FOUND;
}

/* the remote task, going back: a download stopped, its file closed */
static int busy(void)
{
    static int asked;
    struct wlgw_status s;

    if (!asked) {
        asked = 1;
        wlgw_close();
    }
    wlgw_status(&s);
    return s.open;
}

const struct app_def app_def = {
    .name = "WLGW",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = kit_wifi_start,
    .card_ready = kit_wifi_card,
    .card_poll = wlgw_poll,
    .leaving = kit_wifi_leave,
    .switching_off = kit_wifi_off,
    .card_busy = busy,
    .keep_tune = 1,
    .page_name = wlgw_ui_page_name,
    .shell = &kit_page_shell,
    .page = &page,
    .station = &kit_station,            /* the station page, from a call touched */
};

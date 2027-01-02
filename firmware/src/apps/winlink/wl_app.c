/* WINLINK.BIN: MENU > PACKET > WINLINK, ShackBox's page (wl_ui.c) as a card
 * app on the kit's page (apps/kit/kit_page.h, docs/APP_PLATFORM.md): the
 * mail in \SHACKBOX\WINLINK and a session by Wi-Fi (kit_wifi.h) or over
 * ARDOP (app/ardop.h).
 *
 * Transmit only through ARDOP, as ARDOP.BIN's: CONNECT, a touch, on the
 * shared path, behind Transmit ON, ARDOP's lock and its limits. The password is typed here and
 * kept in this app's RAM only: gone at EXIT. */
#include "app_kit.h"
#include "ardop.h"
#include "gen_tx.h"
#include "kit_page.h"
#include "kit_station.h"
#include "kit_wifi.h"
#include "lang.h"
#include "remote.h"
#include "wl_run.h"
#include "wl_ui.h"
#include "wlgw_run.h"

static const struct remote_command commands[] = {
    { "ardop", "", 0, "ARDOP: the session, the frames, the ID, the 240-an-hour limit, the stack", ardop_cmd },
    { "gen_tx", "[unlock|lock MODE]", 0, "the shared transmit path: its modes' bench locks (unlock: USB only, not saved)", gen_tx_cmd },
    { "wifi", "", 0, "Wi-Fi's state (set it in ShackBox)", kit_wifi_cmd },
};

static const struct kit_page page = {
    .title = STR_MENU_WINLINK,
    .build = wl_ui_build,
    .update = wl_ui_update,
    .closed = wl_ui_closed,
};

static void card_poll(void)
{
    wl_poll();
    wlgw_poll();                        /* the gateway list out of a message (LIST) */
}

/* the remote task, going back: the mail's memory let go (a message written
 * whole), then ARDOP's session ended */
static int busy(void)
{
    static int asked;
    struct wl_status s;

    if (!asked) {
        asked = 1;
        wl_close();
        wlgw_close();
        ardop_close();
    }
    wl_status(&s);
    return s.open || ardop_busy();
}

static void leaving(void)
{
    ardop_abort();                      /* nothing more on the air */
    wl_password_forget();
    kit_wifi_leave();
}

const struct app_def app_def = {
    .name = "WINLINK",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = kit_wifi_start,
    .card_ready = kit_wifi_card,
    .card_poll = card_poll,
    .leaving = leaving,
    .switching_off = kit_wifi_off,
    .card_busy = busy,
    .busy_ms = ARDOP_CLOSE_MS + 3000,
    .keep_tune = 1,
    .shell = &kit_page_shell,
    .page = &page,
    .station = &kit_station,            /* the station page, from a call touched */
};

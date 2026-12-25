/* apps/kit/kit_station.c, the station page in a card app: the one call
 * opens it on the call given; EXIT closes the page and only then is the
 * app's own again; every other input is the app's; each turn of the card's
 * task looks at IDS.BIN and answers the look-up's questions. */
#include "host.h"
#include <string.h>
#include "keys.h"
#include "dials.h"
#include "kit_station.h"
#include "stn_ui.h"

static int open_, closes, ids, cards;
static char call[24];
void stn_open_call(const char *c) { strncpy(call, c, sizeof call - 1); open_ = 1; }
void stn_ui_close(void) { open_ = 0; closes++; }
int stn_ui_is_open(void) { return open_; }
void ids_poll(void) { ids++; }
void stn_card_poll(void) { CHECK_EQ(ids, cards + 1); cards++; }

int main(void)
{
    struct input_event exit_down = { .type = INPUT_KEY, .id = KEY_EXIT, .value = 1 };
    struct input_event exit_up = { .type = INPUT_KEY, .id = KEY_EXIT, .value = 0 };
    struct input_event menu = { .type = INPUT_KEY, .id = KEY_MENU, .value = 1 };
    struct input_event dial = { .type = INPUT_DIAL, .id = DIAL_MAIN, .value = 4 };

    /* closed: every input is the app's */
    CHECK(!kit_station_is_open());
    CHECK_EQ(kit_station.input(&exit_down), 0);
    CHECK_EQ(closes, 0);
    kit_station_open("K1ABC");
    CHECK_STR(call, "K1ABC");
    CHECK(kit_station_is_open());
    /* open: EXIT closes it and goes no further; the rest is the app's */
    CHECK_EQ(kit_station.input(&dial), 0);
    CHECK_EQ(kit_station.input(&menu), 0);
    CHECK_EQ(kit_station.input(&exit_up), 0);
    CHECK_EQ(closes, 0);
    CHECK_EQ(kit_station.input(&exit_down), 1);
    CHECK_EQ(closes, 1);
    CHECK_EQ(kit_station.input(&exit_down), 0);     /* the next one leaves the app */
    kit_station_open(0);                            /* no call: a page that says so, not a crash */
    CHECK_STR(call, "");
    kit_station.card_turn();
    kit_station.card_turn();
    CHECK_EQ(cards, 2);
    return check_done("test_kit_station");
}

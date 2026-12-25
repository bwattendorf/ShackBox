/* apps/kit/kit_station.c with app/stn_guard.c, the station page in a card
 * app: the one call opens it on the call given; while it is open its keys
 * and dials reach nothing under it (but the AF knob's), so MULTI can not
 * pick or answer on the app's page; EXIT closes the page and only then is
 * the app's own again, except that with the radio sending or a sender armed
 * the same EXIT is the app's too: it leaves, and the sending stops. Each
 * turn of the card's task looks at IDS.BIN and answers the look-up's
 * questions. */
#include "host.h"
#include <string.h>
#include "keys.h"
#include "dials.h"
#include "gen_tx.h"
#include "radio.h"
#include "kit_station.h"
#include "stn_guard.h"
#include "stn_ui.h"

static int open_, closes, ids, cards;
static char call[24];
void stn_open_call(const char *c) { strncpy(call, c, sizeof call - 1); open_ = 1; }
void stn_ui_close(void) { open_ = 0; closes++; }
int stn_ui_is_open(void) { return open_; }
static int plugs;
void ids_poll(void) { ids++; }
void cp_card_poll(void) { CHECK_EQ(ids, plugs + 1); plugs++; }      /* the code plug before the question */
void stn_card_poll(void) { CHECK_EQ(ids, cards + 1); CHECK_EQ(plugs, cards + 1); cards++; }

/* the transmitter's state, as the guard asks for it */
struct radio_tx_state radio_tx;
volatile int radio_want_tx = -1;
static int armed_kind = -1, own;
static const struct gen_tx_mode *now_;
int gen_tx_armed(int kind) { CHECK(kind >= 0 && kind < GEN_TX_KINDS); return kind == armed_kind; }
const struct gen_tx_mode *gen_tx_now(void) { return now_; }
static int own_sending(void) { return own; }

static int in(int type, int id, int value)
{
    struct input_event e = { .type = type, .id = id, .value = value };

    return kit_station.input(&e);
}

/* open, something sends or waits to: the first EXIT closes the page and is
 * the app's as well */
static void exit_while(void)
{
    int c = closes;

    CHECK_EQ(stn_sending(), 1);
    kit_station_open("K1ABC");
    CHECK_EQ(in(INPUT_KEY, KEY_EXIT, 1), 0);
    CHECK_EQ(closes, c + 1);
}

int main(void)
{
    static const struct gen_tx_mode m;

    /* closed: every input is the app's */
    CHECK(!kit_station_is_open());
    CHECK_EQ(in(INPUT_KEY, KEY_EXIT, 1), 0);
    CHECK_EQ(in(INPUT_KEY, KEY_EXIT, 0), 0);
    for (int d = 0; d < DIAL_COUNT; d++)
        CHECK_EQ(in(INPUT_DIAL, d, 4), 0);
    CHECK_EQ(in(INPUT_KEY, KEY_XFC, 1), 0);         /* held while the page opens */
    CHECK_EQ(closes, 0);
    kit_station_open("K1ABC");
    CHECK_STR(call, "K1ABC");
    CHECK(kit_station_is_open());
    /* open: nothing goes further but the AF knob, and the letting go of a
     * key pressed before it opened (XFC would stay held for ever) */
    CHECK_EQ(in(INPUT_KEY, KEY_XFC, 0), 0);
    for (int d = 0; d < DIAL_COUNT; d++)
        CHECK_EQ(in(INPUT_DIAL, d, 4), d != DIAL_AF);
    for (int k = KEY_NONE + 1; k < KEY_COUNT; k++)
        if (k != KEY_EXIT) {
            CHECK_EQ(in(INPUT_KEY, k, 1), k != KEY_AF_PUSH);
            CHECK_EQ(in(INPUT_KEY, k, 0), k != KEY_AF_PUSH);
        }
    CHECK_EQ(in(INPUT_TOUCH, TOUCH_DOWN, 0), 1);    /* LVGL has it; not the app's keys */
    CHECK_EQ(closes, 0);
    CHECK_EQ(in(INPUT_KEY, KEY_MULTI_PUSH, 1), 1);
    CHECK_EQ(in(INPUT_KEY, KEY_EXIT, 1), 1);        /* EXIT closes it and goes no further */
    CHECK_EQ(closes, 1);
    CHECK_EQ(in(INPUT_KEY, KEY_EXIT, 0), 1);        /* nor its letting go */
    CHECK_EQ(in(INPUT_KEY, KEY_MULTI_PUSH, 0), 1);  /* pressed on the page, let go after it */
    CHECK_EQ(in(INPUT_KEY, KEY_MULTI_PUSH, 1), 0);  /* the next one is the app's */
    CHECK_EQ(in(INPUT_KEY, KEY_EXIT, 1), 0);        /* the next one leaves the app */
    CHECK_EQ(closes, 1);

    /* sending, asked to, under way in gen_tx, any mode armed (RTTY, PSK,
     * OLIVIA, JS8, FT8, WSPR, APRS ... waiting for its slot), and what a
     * sender of the program's own says */
    CHECK_EQ(stn_sending(), 0);
    radio_tx.on = 1;
    exit_while();                       /* the radio sending */
    radio_tx.on = 0;
    radio_want_tx = 5;
    exit_while();                       /* the radio asked to send */
    radio_want_tx = 0;
    CHECK_EQ(stn_sending(), 0);
    now_ = &m;
    exit_while();                       /* gen_tx sending */
    now_ = 0;
    for (armed_kind = 0; armed_kind < GEN_TX_KINDS; armed_kind++)
        exit_while();                       /* a mode armed */
    armed_kind = -1;
    CHECK_EQ(stn_sending(), 0);
    own = 1;
    CHECK_EQ(stn_sending(), 0);
    stn_sending_also(own_sending);
    exit_while();                       /* the program's own sender */
    own = 0;
    CHECK_EQ(stn_sending(), 0);

    kit_station_open(0);                            /* no call: a page that says so, not a crash */
    CHECK_STR(call, "");
    kit_station.card_turn();
    kit_station.card_turn();
    CHECK_EQ(cards, 2);
    return check_done("test_kit_station");
}

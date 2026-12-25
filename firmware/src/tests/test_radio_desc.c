/* board/radio_desc.h: the IC-705's description is what the firmware does
 * today, taken from the drivers themselves (keys.c, dials.c, radio_band.c,
 * civ.h, board.h), and the IC-9700's says what is known and what is not. */
#include "host.h"
#include "lib.h"
#include "radio.h"
#include "radio_band.h"
#include "../drivers/keys.c"
#undef N
#include "../app/civ.h"
#include "../board/api.h"
#include "../board/radio_desc.h"
#include "../board/config.c"

static uint8_t sub_regs[SUBLINK_REGS];

const uint8_t *sublink_regs(void) { return sub_regs; }
unsigned adc_read(int ch) { return 1023; }
int radio_lo_bad(void) { return 0; }

/* what must hold for any radio */
static void sound(const struct radio_desc *d)
{
    CHECK(d->receivers >= 1);
    CHECK(d->tx_rx >= 0 && d->tx_rx < d->receivers);
    CHECK(d->tx_rx_sat < d->receivers);
    CHECK_EQ(radio_desc_tx_rx(d, 0), d->tx_rx);
    CHECK_EQ(radio_desc_tx_rx(d, 1), d->tx_rx_sat);
    CHECK(d->n_bands > 0 && d->lcd_w && d->lcd_h);
    for (int i = 0; i < d->n_bands; i++) {
        const struct radio_desc_band *b = &d->bands[i];

        CHECK(b->lo < b->hi);
        CHECK(!i || b->lo > d->bands[i - 1].hi);
        CHECK(radio_desc_receives(d, b->lo) && radio_desc_receives(d, b->hi));
        CHECK(!radio_desc_receives(d, b->lo - 1) && !radio_desc_receives(d, b->hi + 1));
    }
    for (int i = 0; i < d->n_keys; i++) {
        CHECK(d->keys[i].rx < d->receivers);
        CHECK(radio_desc_key(d, d->keys[i].name) == &d->keys[i]);       /* no name twice */
        for (int j = 0; j < i; j++)     /* no two keys do one thing */
            CHECK(!d->keys[i].key || d->keys[i].key != d->keys[j].key);
    }
    for (int i = 0; i < d->n_dials; i++) {
        CHECK(d->dials[i].dial < DIAL_COUNT && d->dials[i].rx < d->receivers);
        for (int j = 0; j < i; j++)
            CHECK(d->dials[i].dial < 0 || d->dials[i].dial != d->dials[j].dial);
    }
    CHECK(!radio_desc_key(d, "no such key"));
    CHECK(!radio_desc_key(d, ""));
}

static void ic705(void)
{
    const struct radio_desc *d = &radio_desc_ic705;
    uint32_t p = board_config.present;

    CHECK_STR(d->card_folder, board_config.card_folder);
    CHECK_EQ(d->lcd_w, board_config.width);
    CHECK_EQ(d->lcd_h, board_config.height);
    CHECK_EQ(d->civ_addr, CIV_ADDR_DEFAULT);
    CHECK_EQ(d->receivers, 1);
    CHECK_EQ(radio_desc_tx_rx(d, 1), -1);       /* no satellite mode: nothing to key on */

    /* every key and dial the drivers have, by the drivers' own names */
    CHECK_EQ(d->n_keys, KEY_COUNT - 1);
    for (int k = KEY_NONE + 1; k < KEY_COUNT; k++) {
        const struct radio_desc_key *e = radio_desc_key(d, key_name((enum key)k));

        CHECK(e && e->key == (enum key)k && !e->keys_tx);
    }
    CHECK_EQ(d->n_dials, DIAL_COUNT);
    for (int i = 0; i < d->n_dials; i++)
        CHECK_EQ(d->dials[i].dial, i);

    /* the receiver's own gate, at its edges, at each band record's start
     * and in steps across everything */
    static const uint32_t at[] = { 0, 1, 29999, 30000, 469999999, 470000000, 1296200000, 0xFFFFFFFF };

    for (unsigned i = 0; i < sizeof at / sizeof at[0]; i++)
        CHECK_EQ(radio_desc_receives(d, at[i]), radio_can_tune(at[i]));
    for (uint32_t hz = 0; hz < 1400000000u; hz += 999983)
        CHECK_EQ(radio_desc_receives(d, hz), radio_can_tune(hz));

    CHECK_EQ(d->wifi == RD_YES, !!(p & BOARD_WIFI));
    CHECK_EQ(d->bluetooth == RD_YES, !!(p & BOARD_BLUETOOTH));
    CHECK_EQ(d->gps == RD_YES, !!(p & BOARD_GPS));
    CHECK_EQ(d->battery == RD_YES, !!(p & BOARD_BATTERY));
    CHECK_EQ(d->sharc == RD_YES, !!(p & BOARD_SHARC));
}

static void ic9700(void)
{
    const struct radio_desc *d = &radio_desc_ic9700;
    int tx = 0, sub = 0, mapped = 0;

    CHECK_EQ(d->receivers, 2);
    CHECK_EQ(radio_desc_tx_rx(d, 0), RD_MAIN);
    CHECK_EQ(radio_desc_tx_rx(d, 1), RD_SUB);   /* the uplink */
    CHECK_EQ(d->civ_addr, 0xA2);
    CHECK(d->civ_addr != radio_desc_ic705.civ_addr);
    CHECK_STR(d->card_folder, "IC-9700");

    CHECK(radio_desc_receives(d, 145900000) && radio_desc_receives(d, 1296200000));
    CHECK(!radio_desc_receives(d, 14074000));   /* no HF */
    CHECK(!radio_desc_receives(d, 131550000));  /* no airband: no ACARS */
    CHECK(!radio_desc_receives(d, 162025000));  /* no AIS */

    /* not known, and said so */
    CHECK_EQ(d->lcd_sure, RD_UNKNOWN);
    CHECK_EQ(d->usb_to_cpu, RD_UNKNOWN);

    for (int i = 0; i < d->n_keys; i++) {
        tx += d->keys[i].keys_tx;
        mapped += d->keys[i].key != KEY_NONE;
        sub += d->keys[i].rx == RD_SUB;
    }
    CHECK_EQ(tx, 1);
    CHECK(radio_desc_key(d, "transmit")->keys_tx);
    CHECK_EQ(radio_desc_key(d, "TRANSMIT")->key, KEY_NONE);     /* wired to nothing */
    CHECK_EQ(sub, 1);
    CHECK(mapped > 0 && mapped < d->n_keys);
    /* the way out of every page is there */
    CHECK_EQ(radio_desc_key(d, "EXIT")->key, KEY_EXIT);
    CHECK_EQ(radio_desc_key(d, "MENU")->key, KEY_MENU);
}

int main(void)
{
    sound(&radio_desc_ic705);
    sound(&radio_desc_ic9700);
    ic705();
    ic9700();
    return check_done("test_radio_desc");
}

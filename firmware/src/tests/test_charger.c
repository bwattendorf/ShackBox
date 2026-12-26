/* charger.c: what a poll that did not read the source says (the
 * transmitter's 10 W ask for external DC, drivers/tx_guard.h), with
 * tx_guard behind it as radio.c has it */
#include "host.h"
#include "lib.h"
#include "../drivers/charger.c"
#include "tx_guard.h"

struct i2c_bus i2c_riic1;
static uint16_t reg[64];
static int dead[64], bus_dead;          /* a register, or all, that does not answer */

int i2c_read(struct i2c_bus *bus, uint8_t dev, const uint8_t *wr, int nw, uint8_t *buf, int n)
{
    if (bus_dead || (dev == CHARGER && dead[wr[0]]))
        return -1;
    if (dev == DETECTOR) {
        buf[0] = 0;
        return 0;
    }
    buf[0] = (uint8_t)reg[wr[0]];
    buf[1] = (uint8_t)(reg[wr[0]] >> 8);
    return 0;
}

int i2c_write(struct i2c_bus *bus, uint8_t dev, const uint8_t *wr, int nw)
{
    return bus_dead ? -1 : 0;
}

#define VBUS(mv) (uint16_t)(((mv) - 3200) / 64 << 8)
static uint32_t vdl_n;

/* a second of the radio's: the charger polled, tx_guard fed as tx_poll does
 * (VDL 13.1 V all the while) */
static int second(void)
{
    charger_poll();
    for (int i = 0; i < 100; i++) {
        host_ticks += 10 * TICKS_PER_MS;
        if (i % 10 == 0)
            vdl_n++;
        tx_guard_supply_feed(10, vdl_n << 16 | 674, 0, charger.ok ? charger_power() : -1, charger.polls,
                             (ticks() - charger.at) / TICKS_PER_MS);
    }
    return tx_guard_ceiling();
}

static void on_dc(void)
{
    static const uint8_t cal[4] = { 130, 118, 66, 59 };

    bus_dead = 0;
    memset(dead, 0, sizeof dead);
    reg[0x20] = ST_SOURCE;
    reg[0x26] = VBUS(12800);
    tx_guard_keyed(0);
    tx_guard_init();
    CHECK_EQ(tx_guard_supply_cal(cal), 1);
    CHECK_EQ(second(), 100);
    CHECK_EQ(charger_power(), CHARGER_ON_DC);
    tx_guard_keyed(1);
    CHECK_EQ(second(), 100);
}

int main(void)
{
    unsigned n;

    /* VBUS not read once, now and then: nothing said, nothing lost */
    on_dc();
    for (int miss = 0; miss < 20; miss++) {
        n = charger.polls;
        dead[0x26] = 1;
        CHECK_EQ(second(), 100);
        CHECK_EQ(charger.polls, n);     /* not a reading */
        dead[0x26] = 0;
        CHECK_EQ(second(), 100);
        CHECK_EQ(charger.polls, n + 1);
    }
    /* not read any more: 5 W 3 s after the last that was, for this
       transmission, and the old one says DC to nobody */
    on_dc();
    dead[0x26] = 1;
    second();
    second();
    CHECK_EQ(charger_power(), CHARGER_ON_DC);
    CHECK_EQ(second(), 50);
    CHECK_EQ(charger_power(), CHARGER_ON_USB);
    dead[0x26] = 0;
    CHECK_EQ(second(), 50);
    tx_guard_keyed(0);                  /* over: DC again, on the screen too */
    CHECK_EQ(tx_guard_ceiling(), 100);
    CHECK_EQ(second(), 100);
    /* the charger silent altogether: the same */
    on_dc();
    bus_dead = 1;
    second();
    CHECK_EQ(tx_guard_ceiling(), 100);
    second();
    CHECK_EQ(second(), 50);
    /* the source gone, and it says so: at that poll, VBUS read or not */
    for (int d = 0; d < 2; d++) {
        on_dc();
        reg[0x20] = 0;
        dead[0x26] = d;
        CHECK_EQ(second(), 50);
        CHECK_EQ(charger_power(), CHARGER_ON_BATTERY);
    }
    /* DC out, USB still in: at that poll */
    on_dc();
    reg[0x26] = VBUS(5000);
    CHECK_EQ(second(), 50);
    CHECK_EQ(charger_power(), CHARGER_ON_USB);
    /* read, and nothing there (0): no DC */
    on_dc();
    reg[0x26] = 0;
    CHECK_EQ(second(), 50);
    return check_done("test_charger");
}

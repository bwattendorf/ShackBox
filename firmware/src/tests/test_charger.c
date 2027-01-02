/* charger.c: what a poll that did not read the source says (the
 * transmitter's 10 W ask for external DC, drivers/tx_guard.h), with
 * tx_guard behind it as radio.c has it */
#include "host.h"
#include "lib.h"
#include "../drivers/charger.c"
#include "tx_guard.h"

struct i2c_bus i2c_riic1;
static uint16_t reg[64];
static uint16_t wrote[64];
static uint8_t det;                     /* the detector's register 3 */
static int dead[64], bus_dead;          /* a register, or all, that does not answer */

int i2c_read(struct i2c_bus *bus, uint8_t dev, const uint8_t *wr, int nw, uint8_t *buf, int n)
{
    if (bus_dead || (dev == CHARGER && dead[wr[0]]))
        return -1;
    if (dev == DETECTOR) {
        buf[0] = det;
        return 0;
    }
    buf[0] = (uint8_t)reg[wr[0]];
    buf[1] = (uint8_t)(reg[wr[0]] >> 8);
    return 0;
}

int i2c_write(struct i2c_bus *bus, uint8_t dev, const uint8_t *wr, int nw)
{
    if (bus_dead)
        return -1;
    wrote[wr[0]] = (uint16_t)(wr[1] | wr[2] << 8);
    return 0;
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

/* the input's limit and the charge current by source: the DC jack's own,
 * with a PC on the USB port too; without a voltage, the detector's */
static void test_kinds(void)
{
    memset(reg, 0, sizeof reg);
    memset(dead, 0, sizeof dead);
    bus_dead = 0;
    det = 1;                            /* a PC's port */
    reg[0x20] = ST_SOURCE;
    reg[0x26] = VBUS(5000);
    charger_poll();
    CHECK_EQ(charger.input_ma, 500);
    CHECK_EQ(charger.charge_ma, 64);
    reg[0x26] = VBUS(13800);            /* DC in as well */
    charger_poll();
    CHECK_EQ(charger.input_ma, 2800);
    CHECK_EQ(charger.charge_ma, 192);
    CHECK_EQ(wrote[0x0E], 2800 / 50 << 8);
    CHECK_EQ(wrote[0x02], 192 / 64 << 6);
    CHECK_EQ(charger.usb_code, 1);      /* the screen still says what the port sees */
    dead[0x26] = 1;                     /* not read: never more than the port may give */
    charger_poll();
    CHECK_EQ(charger.input_ma, 500);
    dead[0x26] = 0;
    reg[0x26] = VBUS(5000);             /* DC out: at that poll */
    charger_poll();
    CHECK_EQ(charger.input_ma, 500);
    CHECK_EQ(wrote[0x0E], 500 / 50 << 8);
    det = 0;                            /* DC alone */
    reg[0x26] = VBUS(13800);
    charger_poll();
    CHECK_EQ(charger.input_ma, 2800);
    reg[0x20] = 0;                      /* nothing in: nothing charged */
    charger_poll();
    CHECK_EQ(charger.charge_ma, 0);
    reg[0x20] = ST_SOURCE;              /* Charging (Power ON) off: the limit only */
    charger.enabled = 0;
    charger_poll();
    CHECK_EQ(charger.charge_ma, 0);
    CHECK_EQ(charger.input_ma, 2800);
    charger.enabled = 1;
}

/* the percentage on the screen stays while transmitting; the one that
 * decides follows the voltage */
static void test_shown(void)
{
    int full;

    memset(reg, 0, sizeof reg);
    charger.polls = 0;
    reg[0x2C] = (7600 - 2880) / 64;     /* 7.6 V, 512 mA out */
    reg[0x28] = 2;
    for (int i = 0; i < 3; i++)
        charger_poll();
    full = charger_percent();
    CHECK(full > 40);
    CHECK_EQ(charger_percent_shown(), full);
    reg[0x2C] = (7000 - 2880) / 64;     /* keyed: 2 A, 7.0 V */
    reg[0x28] = 8;
    charger_poll();
    CHECK(charger_percent() < 10);
    CHECK_EQ(charger_percent_shown(), full);
    reg[0x2C] = (6100 - 2880) / 64;     /* so low that it is no sag */
    charger_poll();
    CHECK_EQ(charger_percent_shown(), 0);
    reg[0x2C] = (7400 - 2880) / 64;     /* unkeyed: the new one at once */
    reg[0x28] = 2;
    charger_poll();
    CHECK_EQ(charger_percent_shown(), charger_percent());
    CHECK(charger_percent_shown() < full);
    reg[0x20] = ST_SOURCE;              /* no battery: none shown */
    reg[0x2C] = 0;
    charger_poll();
    CHECK_EQ(charger_percent_shown(), -1);
}

/* a transmission at low power draws less than HEAVY_MA and still pulls the
 * voltage down; and the ADC's reading is one poll old, so the first after a
 * transmission is from it (#273) */
static void test_shown_low_power(void)
{
    int full, moved = 0;

    memset(reg, 0, sizeof reg);
    charger.polls = 0;
    charger.transmitting = 0;
    reg[0x2C] = (7616 - 2880) / 64;     /* receiving: 7.62 V, 256 mA out */
    reg[0x28] = 1;
    for (int i = 0; i < 3; i++)
        charger_poll();
    full = charger_percent_shown();
    CHECK_EQ(full, charger_percent());
    for (int over = 0; over < 5; over++) {
        charger.transmitting = 1;       /* keyed: the first reading is from before */
        charger_poll();
        moved += charger_percent_shown() != full;
        reg[0x2C] = (7424 - 2880) / 64; /* 768 mA, 7.42 V */
        reg[0x28] = 3;
        for (int i = 0; i < 10; i++) {
            charger_poll();
            moved += charger_percent_shown() != full;
        }
        CHECK(charger_percent() < full - 10);
        charger.transmitting = 0;       /* over: this reading is still from it */
        charger_poll();
        moved += charger_percent_shown() != full;
        reg[0x2C] = (7616 - 2880) / 64;
        reg[0x28] = 1;
        charger_poll();
        moved += charger_percent_shown() != full;
    }
    CHECK_EQ(moved, 0);
    reg[0x2C] = (7488 - 2880) / 64;     /* really lower afterwards: shown at once */
    charger_poll();
    CHECK_EQ(charger_percent_shown(), charger_percent());
    CHECK(charger_percent_shown() < full);
    reg[0x2C] = (6144 - 2880) / 64;     /* under LOW_MV: shown, transmitting or not */
    charger.transmitting = 1;
    charger_poll();
    CHECK_EQ(charger_percent_shown(), 0);
    charger.transmitting = 0;
}

/* the first poll reads what the ADC held before we asked it: never kept,
 * also when the radio transmits at the second (#273) */
static void test_shown_first(void)
{
    memset(reg, 0, sizeof reg);
    memset(&charger, 0, sizeof charger);
    charger.enabled = 1;
    rest_mv = asked = 0;
    charger_poll();                     /* no conversion yet: 2.88 V */
    reg[0x2C] = (7616 - 2880) / 64;
    reg[0x28] = 8;
    charger.transmitting = 1;
    charger_poll();
    CHECK(charger_percent_shown() > 40);
    charger.transmitting = 0;
}

/* the percentage against Icom's own picture of the battery: ten steps, read
 * off stock E140 in the emulator with the voltage set (docs/ic705/BOARD.md).
 * Ours in the middle of each step, within 5 points; and what refuses to
 * transmit, 2 % and under, at the voltage it was before that table */
static void test_icom_steps(void)
{
    /* mV half way between the step's two edges, Icom's level there */
    static const struct { int mv, level; } icom[] = {
        { 7120, 20 }, { 7215, 30 }, { 7296, 40 }, { 7350, 50 }, { 7431, 60 },
        { 7548, 70 }, { 7674, 80 }, { 7818, 90 }, { 8100, 100 },
    };
    int last = -1;

    memset(&charger, 0, sizeof charger);
    charger.ok = 1;
    charger.polls = 3;
    for (int i = 0; i < (int)(sizeof icom / sizeof icom[0]); i++) {
        charger.vbat_mv = icom[i].mv;
        CHECK(charger_percent() >= icom[i].level - 5 && charger_percent() <= icom[i].level + 5);
    }
    for (int mv = 6000; mv <= 8500; mv++) {
        charger.vbat_mv = mv;
        CHECK(charger_percent() >= last);
        last = charger_percent();
        CHECK_EQ(last <= 2, mv < 6825);         /* as before: 3 % from 6.83 V */
    }
    CHECK_EQ(last, 100);
    charger.vbat_mv = 6600;
    CHECK_EQ(charger_percent(), 0);
}

/* "charger batt": what the percentage is made from, in one line */
static void test_line(void)
{
    char t[256];

    memset(reg, 0, sizeof reg);
    memset(&charger, 0, sizeof charger);
    charger.enabled = 1;
    reg[0x2C] = 74;
    reg[0x28] = 1;
    for (int i = 0; i < 3; i++)
        charger_poll();
    charger.transmitting = 1;
    reg[0x2C] = 71;
    reg[0x28] = 3;
    charger_poll();
    charger_line(t, sizeof t, 800, 7351);
    CHECK_STR(t, "battery: AN7 800 = 7351 mV; charger 71 = 7424 mV, out 768 mA, in 0 mA; 59 % now, 75 % shown "
                 "(from 7616 mV); on the battery, transmitting, not charging");
    charger.transmitting = 0;
}

/* before deep standby (#243): on the battery alone the charger is put back
 * in its low-power mode, stock's boot's own word; with a source in it is
 * left to charge; a silent charger stops nothing */
static void test_standby(void)
{
    bus_dead = 0;
    memset(dead, 0, sizeof dead);
    memset(wrote, 0, sizeof wrote);
    reg[0x20] = ST_SOURCE;
    charger_standby();
    CHECK_EQ(wrote[0x00], 0);
    reg[0x20] = 0;
    charger_standby();
    CHECK_EQ(wrote[0x00], 0x860F);
    CHECK(wrote[0x00] & 0x8000);                /* EN_LWPWR */
    CHECK(wrote[0x00] & 0x0001);                /* CHRG_INHIBIT */
    memset(wrote, 0, sizeof wrote);
    dead[0x20] = 1;                             /* the status not read: on the battery, for all we know */
    charger_standby();
    CHECK_EQ(wrote[0x00], 0x860F);
    dead[0x20] = 0;
    bus_dead = 1;
    memset(wrote, 0, sizeof wrote);
    charger_standby();
    CHECK_EQ(wrote[0x00], 0);
    bus_dead = 0;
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
    test_kinds();
    test_shown();
    test_shown_low_power();
    test_shown_first();
    test_icom_steps();
    test_line();
    test_standby();
    return check_done("test_charger");
}

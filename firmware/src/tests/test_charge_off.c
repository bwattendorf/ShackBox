/* charge_off.c: charging with the radio switched off (#143). The whole loop
 * run against a made-up charger, key and clock until it sleeps */
#include <setjmp.h>
#include "host.h"
#include "lib.h"
#define DMA_STOP_H                      /* the DMAC's registers: counted here */
static int dma_stops;
static void dma_stop_all(void)
{
    dma_stops++;
}
#define PINS_H                          /* interrupts off: noted here */
static int irq_off;
static uint32_t pins_irq_off(void)
{
    irq_off = 1;
    return 0;
}
#include "../drivers/charge_off.c"

struct charger_state charger;
struct i2c_bus i2c_riic1;

static jmp_buf out;
static int dark, wdt_on, led_off, offs, standby;    /* standby: 1 on the press, 2 on the release */
static int low_power;                   /* charger_standby()s, each before the standby and in the dark */
static uint32_t now, polls, kick_at, kick_worst;             /* ms */
static uint32_t src_gone, src_back, dead_from, press_at, press_to, held_to;
static int in_order;
static uint32_t seen_ticks, part;

/* @ms go by; now from ticks(), which moves a little at each look too */
static void pass(uint32_t ms)
{
    host_ticks += ms * TICKS_PER_MS;
    part += host_ticks - seen_ticks;
    seen_ticks = host_ticks;
    now += part / TICKS_PER_MS;
    part %= TICKS_PER_MS;
}

static int source_now(void)
{
    return !(src_gone && now >= src_gone && !(src_back && now >= src_back));
}

int charger_no_battery(void)
{
    return charger.ok && charger.source && charger.polls > 1 && charger.vbat_mv < 5500;
}

void charger_poll(void)
{
    if (!dark || !irq_off || !dma_stops || !wdt_on)
        in_order = 0;
    if (polls == 0)
        CHECK_EQ(i2c_riic1.ready, 0);   /* the bus set up afresh */
    polls++;
    pass(8);                            /* what the real one takes */
    charger.ok = !(dead_from && now >= dead_from);
    if (charger.ok) {
        charger.source = source_now();
        charger.polls++;
    }
}

void charger_switch_off(void)
{
    led_off++;
}

/* the charger's low-power mode (#243): asked before the standby, the bus set up afresh if nothing used it yet */
void charger_standby(void)
{
    if (standby || offs)                /* before the radio goes to standby, by either way */
        in_order = 0;
    if (polls == 0)
        CHECK_EQ(i2c_riic1.ready, 0);   /* the bus set up afresh */
    low_power++;
}

int power_key(void)                     /* asked once a round: the clock goes on by it */
{
    pass(1);
    if (now > 40000000)
        longjmp(out, 9);
    return now < held_to || (press_at && now >= press_at && now < press_to);
}

void power_dark(void)
{
    dark = 1;
}

void power_off(void)
{
    offs++;
    longjmp(out, 1);
}

void power_standby(int on_release)
{
    standby = on_release ? 2 : 1;
    wdt_on = 0;
    longjmp(out, 2);
}

void wdt_start(void)
{
    wdt_on = 1;
    kick_at = now;
}

void wdt_kick(void)
{
    if (now - kick_at > kick_worst)
        kick_worst = now - kick_at;
    kick_at = now;
}

static void fresh(void)
{
    charger = (struct charger_state){ .ok = 1, .enabled = 0, .source = 1, .polls = 9, .vbat_mv = 7600 };
    i2c_riic1.ready = 1;
    dark = irq_off = wdt_on = led_off = offs = standby = dma_stops = low_power = 0;
    now = polls = kick_worst = part = 0;
    seen_ticks = host_ticks;
    src_gone = src_back = dead_from = press_at = press_to = held_to = 0;
    in_order = 1;
}

static void run(void)
{
    if (!setjmp(out))
        charge_off_run();
}

/* no source, no answer, no battery: the plain switch-off, nothing else touched
 * but the charger, put in its low-power mode first (#243) */
static void plain(void)
{
    for (int k = 0; k < 3; k++) {
        fresh();
        if (k == 0)
            charger.source = 0;
        else if (k == 1)
            charger.ok = 0;
        else
            charger.vbat_mv = 3000;
        run();
        CHECK_EQ(offs, 1);
        CHECK_EQ(dark, 0);
        CHECK_EQ(low_power, 1);         /* the charger told, before power_off() */
        CHECK_EQ(in_order, 1);
        CHECK_EQ(dma_stops, 0);
        CHECK_EQ(polls, 0);
        CHECK_EQ(wdt_on, 0);
        CHECK_EQ(charger.enabled, 0);
    }
}

/* on a cable: the charger looked at once a second for hours; then POWER */
static void hours(void)
{
    fresh();
    press_at = 8 * 3600000u;
    press_to = press_at + 200;
    run();
    CHECK_EQ(offs, 0);
    CHECK_EQ(standby, 2);               /* woken as the key is let go */
    CHECK_EQ(low_power, 1);             /* asked each time; with a source in it does nothing (test_charger) */
    CHECK(now + 2 >= press_at + CHARGE_OFF_KEY_MS && now < press_at + 100);/* while it is still held */
    CHECK(polls > 28500 && polls <= 28802);
    CHECK_EQ(charger.enabled, 1);
    CHECK_EQ(led_off, 1);
    CHECK_EQ(in_order, 1);
    CHECK_EQ(dma_stops, 1);
    CHECK(kick_worst < 131 / 2);        /* the chip's watchdog: 131 ms */
}

/* the first look is at once: the light does not wait a second */
static void at_once(void)
{
    fresh();
    press_at = 60;
    press_to = 300;
    run();
    CHECK_EQ(polls, 1);
}

static void cable_out(void)
{
    fresh();
    src_gone = 10000;
    run();
    CHECK_EQ(standby, 1);               /* the real switch-off: POWER's press wakes */
    CHECK(now >= 12000 && now < 14000);
    CHECK_EQ(led_off, 1);
    /* a cable moved, out for two looks: goes on */
    fresh();
    src_gone = 10000;
    src_back = 11500;
    press_at = 60000;
    press_to = 60500;
    run();
    CHECK_EQ(standby, 2);
    /* the charger silent */
    fresh();
    dead_from = 5000;
    run();
    CHECK_EQ(standby, 1);
    CHECK(now < 9000);
}

static void key(void)
{
    /* a spike shorter than a press */
    fresh();
    press_at = 5000;
    press_to = 5000 + CHARGE_OFF_KEY_MS - 10;
    src_gone = 20000;
    run();
    CHECK_EQ(standby, 1);
    /* still down from the switch-off (power_dark waits; a bounce after it): not a press */
    fresh();
    held_to = 3000;
    src_gone = 20000;
    run();
    CHECK_EQ(standby, 1);
    CHECK(now > 20000);
}

/* the clock's counter going round changes nothing */
static void wrap(void)
{
    fresh();
    seen_ticks = host_ticks = 0xFFFFFFFFu - 500 * TICKS_PER_MS;
    press_at = 10000;
    press_to = 10500;
    run();
    CHECK_EQ(standby, 2);
    CHECK(polls >= 9 && polls <= 11);
}

int main(void)
{
    plain();
    hours();
    at_once();
    cable_out();
    key();
    wrap();
    return check_done("test_charge_off");
}

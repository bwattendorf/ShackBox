/* Charging with the radio switched off (charge_off.h) */
#include "board.h"
#include "charge_off.h"
#include "charger.h"
#include "dma_stop.h"
#include "i2c.h"
#include "pins.h"
#include "power.h"
#include "wdt.h"

void charge_off_begin(struct charge_off *c)
{
    c->look_ms = CHARGE_OFF_LOOK_MS;    /* the first look at once: the LED */
    c->key_ms = 0;
    c->armed = 0;
    c->gone = 0;
}

int charge_off_step(struct charge_off *c, uint32_t ms, int key)
{
    if (!key) {
        c->armed = 1;
        c->key_ms = 0;
    } else if (c->armed) {
        c->key_ms += ms;
        if (c->key_ms >= CHARGE_OFF_KEY_MS)
            return CHARGE_OFF_START;
    }
    c->look_ms += ms;
    if (c->look_ms >= CHARGE_OFF_LOOK_MS) {
        c->look_ms = 0;
        return CHARGE_OFF_LOOK;
    }
    return CHARGE_OFF_STAY;
}

int charge_off_looked(struct charge_off *c, int worth)
{
    c->gone = worth ? 0 : c->gone + 1;
    return c->gone >= CHARGE_OFF_GONE ? CHARGE_OFF_SLEEP : CHARGE_OFF_STAY;
}

int charge_off_worth(void)
{
    return charger.ok && charger.source && !charger_no_battery();
}

void charge_off_run(void)
{
    struct charge_off c;
    uint32_t last;
    int what = CHARGE_OFF_STAY;

    if (!charge_off_worth()) {          /* on the battery alone: off */
        i2c_riic1.ready = 0;            /* a transfer may have been cut short: the bus set up afresh */
        charger_standby();              /* its low-power mode first, as stock's boot leaves it (#243) */
        power_off();
    }
    power_dark();                       /* POWER let go, the rails off */
    pins_irq_off();                     /* nothing else runs from here on */
    dma_stop_all();                     /* the scope's and the SHARC link's: they would go on for hours */
    i2c_riic1.ready = 0;                /* a transfer may have been cut short: the bus set up afresh */
    charger.enabled = 1;                /* SET's Charging (Power ON) is for the radio on */
    charge_off_begin(&c);
    wdt_start();
    last = ticks();
    while (what != CHARGE_OFF_SLEEP && what != CHARGE_OFF_START) {
        uint32_t ms = (ticks() - last) / TICKS_PER_MS;

        wdt_kick();
        if (!ms)
            continue;
        last += ms * TICKS_PER_MS;
        what = charge_off_step(&c, ms, power_key());
        if (what == CHARGE_OFF_LOOK) {
            charger_poll();
            what = charge_off_looked(&c, charge_off_worth());
        }
    }
    charger_switch_off();               /* the LED: nobody keeps it right from now on */
    charger_standby();                  /* the source gone: the charger's low-power mode (#243) */
    power_standby(what == CHARGE_OFF_START);
}

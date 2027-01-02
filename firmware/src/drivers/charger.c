/* Charging while the radio is on (charger.h), as the stock firmware does it
 * (E140, its charger code at 0x20019c00..0x2001a540, its table of limits
 * at 0x202d7cf2; found 2026-12-13):
 *
 * - At power-on stock's boot writes the charger's registers with charging
 *   inhibited (ChargeOption0 0x860F: CHRG_INHIBIT, low-power mode, no
 *   watchdog), 192 mA, 8.384 V, input 500 mA. That is what we find.
 * - The detector (MAX14656) says what the source is: its register 3, low
 *   four bits, mapped to a kind 0..5 (DETECT[]). Stock only reads it.
 *   No code of its gives kind 5: we take that for the DC jack, known by
 *   the input's voltage (KIND_DC) [INF].
 * - Per kind, a limit on the input current and, with the radio on, the
 *   charge current (INPUT_MA[], CHARGE_MA[]: stock's table, the column it
 *   uses while on). Stock charges with more while off; we keep the
 *   small current then too (the radio's power_off leaves the charger as
 *   it is, nothing watches it).
 * - Charging on: ChargeOption0 0x060E (inhibit off, low-power mode off so
 *   the ADC works, watchdog off), MaxChargeVoltage 8.384 V (2 cells).
 *   Off: 0x060F. The chip ends the charge itself when full.
 *
 * BQ25713 registers (TI SLUSD83C): 0x00 ChargeOption0, 0x02 ChargeCurrent
 * (bits 12:6, 64 mA), 0x04 MaxChargeVoltage (bits 14:3, 8 mV), 0x0E
 * IIN_HOST (bits 14:8, 50 mA), 0x20 ChargerStatus (15 AC_STAT, 10
 * IN_FCHRG, 9 IN_PCHRG), 0x26 ADCVBUS (high byte, 64 mV from 3.2 V), 0x28
 * ADCIBAT (high byte ICHG 64 mA, low IDCHG 256 mA), 0x2C ADCVSYSVBAT
 * (64 mV from 2.88 V each), 0x2A ADCIINCMPIN (high byte IIN, 50 mA),
 * 0x3A ADCOption (bit 14 starts a conversion; low byte the channels:
 * stock 0x0D, we measure them all). */
#include "charger.h"
#include "i2c.h"
#include "lib.h"
#include "pins.h"
#include "board.h"

#define CHARGER   0x6B                  /* 7-bit device addresses */
#define DETECTOR  0x35

#define OPTION0_CHARGE  0x060E
#define OPTION0_INHIBIT 0x060F
#define OPTION0_STANDBY 0x860F          /* stock's boot's: inhibited, and the low-power mode on */
#define MAX_VOLTAGE     0x20C0          /* 8384 mV */
#define ADC_ONE_SHOT    0x60FF          /* ADC_START, full scale as stock's, every channel (stock: 0x0D) */

#define ST_SOURCE   (1u << 15)
#define ST_CHARGING (3u << 9)           /* IN_FCHRG, IN_PCHRG */

#define VBUS_UNREAD 3                   /* polls, a second each: tx_guard.h TX_GUARD_PWR_OLD_MS */

/* transmitting pulls the battery's voltage down, at low power too: then, and
 * over HEAVY_MA out of it, the percentage on the screen stays, down to LOW_MV (charger_percent_shown) */
#define HEAVY_MA 1024
#define LOW_MV   6200

#define BATTDS (1u << 5)                /* P10_5: the CHARGE LED, high = on */

/* the detector's code -> the kind of source (stock's 0x202da1d8) */
static const uint8_t DETECT[16] = { 0, 1, 3, 3, 1, 2, 4, 1, 0, 0, 0, 0, 4, 0, 0, 0 };
/* each kind's input limit and, with the radio on, charge current (mA) */
static const uint16_t INPUT_MA[6] = { 500, 500, 1000, 1500, 2000, 2800 };
static const uint16_t CHARGE_MA[6] = { 64, 64, 64, 192, 192, 192 };
#define KIND_DC 5                       /* external DC: the row no detector code gives */

struct charger_state charger = { .enabled = 1 };
uint16_t charger_regs[32];
uint8_t charger_detector_regs[16];
volatile int charger_dump_wanted;

static int charger_reg(uint8_t reg, uint16_t *v)
{
    uint8_t b[2];

    if (i2c_read(&i2c_riic1, CHARGER, &reg, 1, b, 2))
        return -1;
    *v = b[0] | b[1] << 8;
    return 0;
}

static int charger_detector_reg(uint8_t reg, uint8_t *v)
{
    return i2c_read(&i2c_riic1, DETECTOR, &reg, 1, v, 1);
}

static int charger_write(uint8_t reg, uint16_t v)
{
    uint8_t b[3] = { reg, (uint8_t)v, (uint8_t)(v >> 8) };

    return i2c_write(&i2c_riic1, CHARGER, b, 3);
}

/* register @reg to @v if it is not already */
static void set_reg(uint8_t reg, uint16_t v)
{
    uint16_t now;

    if (charger_reg(reg, &now) || now != v)
        charger_write(reg, v);
}

static void led(int on)
{
    pins_output(10, BATTDS, on);
}

static void dump(void)
{
    for (int i = 0; i < 32; i++)
        if (charger_reg((uint8_t)(2 * i), &charger_regs[i]))
            charger_regs[i] = 0xFFFF;
    for (int i = 0; i < 16; i++)
        if (charger_detector_reg((uint8_t)i, &charger_detector_regs[i]))
            charger_detector_regs[i] = 0xFF;
}

void charger_switch_off(void)
{
    led(0);
}

void charger_standby(void)
{
    uint16_t st;

    if (!charger_reg(0x20, &st) && (st & ST_SOURCE))
        return;                         /* a source in: it goes on charging as set */
    charger_write(0x00, OPTION0_STANDBY);
}

static int rest_mv;                     /* the battery's voltage when it last gave little current; 0 none */
static int asked;                       /* a conversion of ours was started */

void charger_poll(void)
{
    uint16_t st, v;
    uint8_t code;
    static int unread;                  /* polls in a row that did not read VBUS */
    static int was_transmitting;
    /* the reading is of the conversion the last poll started */
    int sag = charger.transmitting || was_transmitting;
    int want;

    was_transmitting = charger.transmitting;
    if (charger_dump_wanted) {
        dump();
        charger_dump_wanted = 0;
    }

    if (charger_reg(0x20, &st)) {
        charger.ok = 0;
        led(0);
        return;
    }
    charger.ok = 1;
    charger.status = st;
    /* the ADC's last one-shot, before the source's kind: its voltage says DC */
    if (!charger_reg(0x28, &v)) {
        charger.ichg_ma = (v >> 8 & 0x7F) * 64;
        charger.idchg_ma = (v & 0x7F) * 256;
    }
    if (!charger_reg(0x2C, &v)) {
        charger.vbat_mv = (v & 0xFF) * 64 + 2880;
        charger.vsys_mv = (v >> 8) * 64 + 2880;
        if (asked && (!rest_mv || (!sag && charger.idchg_ma < HEAVY_MA) || charger.vbat_mv < LOW_MV))
            rest_mv = charger.vbat_mv;
    }
    /* not read: this poll says nothing of the source and is not counted, so
       the transmitter's 10 W go when none came for 3 s (tx_guard.h
       tx_guard_supply_feed). Not read again and again: 0, so an old one
       does not say "DC" for good (charger_power) */
    if (!charger_reg(0x26, &v)) {
        charger.vbus_mv = v >> 8 ? (v >> 8) * 64 + 3200 : 0;
        unread = 0;
    } else if (++unread >= VBUS_UNREAD) {
        charger.vbus_mv = 0;
    }
    if (!charger_reg(0x2A, &v))
        charger.iin_ma = (v >> 8) * 50;
    charger.source = !!(st & ST_SOURCE);
    charger.type = 0;
    charger.usb_code = -1;
    if (charger.source && !charger_detector_reg(3, &code)) {
        charger.type = DETECT[code & 15];
        charger.usb_code = code;
    }
    /* The DC jack: the detector sees only the USB port, so a PC there kept
       the input at 500 mA and the charge at 64 with 13.8 V in (found by
       F4JGF, github.com/Sebradio/Open705 c5a0466, MIT). Only by a voltage
       read at this poll: an unread one leaves the detector's kind. */
    if (charger.source && !unread && charger.vbus_mv > CHARGER_DC_MV)
        charger.type = KIND_DC;
    want = charger.source && charger.enabled;

    if (charger.source) {               /* the input's limit, charging or not */
        charger.input_ma = INPUT_MA[charger.type];
        set_reg(0x0E, (uint16_t)(charger.input_ma / 50 << 8));
    }
    if (want) {
        charger.charge_ma = CHARGE_MA[charger.type];
        set_reg(0x04, MAX_VOLTAGE);
        set_reg(0x02, (uint16_t)(charger.charge_ma / 64 << 6));
        set_reg(0x00, OPTION0_CHARGE);
    } else {
        charger.charge_ma = 0;
        set_reg(0x00, OPTION0_INHIBIT);
    }

    /* the ADC's next one-shot, read at the next poll */
    if (!charger_write(0x3A, ADC_ONE_SHOT))
        asked = 1;

    charger.charging = want && (st & ST_CHARGING);
    led(charger.charging);
    if (!unread) {
        charger.at = ticks();
        charger.polls++;
    }
}

int charger_power(void)
{
    if (!charger.ok || !charger.source)
        return CHARGER_ON_BATTERY;
    return charger.vbus_mv > CHARGER_DC_MV ? CHARGER_ON_DC : CHARGER_ON_USB;
}

int charger_no_battery(void)
{
    return charger.ok && charger.source && charger.polls > 1 && charger.vbat_mv < 5500;
}

/* The battery's voltage while receiving against its charge, as Icom's firmware
 * draws it: its picture of the battery has ten steps, and these are the middles
 * between them, from stock E140 in the emulator with the voltage set by hand
 * (docs/ic705/BOARD.md; to be checked on a radio, #273). Under 7 V, where its
 * picture shows one step only, ours from before: the transmit check goes by
 * 2 %. crates/battery has the same points for the time left. A guide, not a
 * fuel gauge: while it charges it reads high. */
static const struct { uint16_t mv; uint8_t pct; } PACK[] = {
    { 8200, 100 }, { 7900, 95 }, { 7740, 85 }, { 7610, 75 }, { 7480, 65 }, { 7380, 55 },
    { 7320, 45 }, { 7270, 35 }, { 7160, 25 }, { 7080, 15 }, { 6900, 4 }, { 6600, 0 },
};

static int percent_of(int mv)
{
    int n = (int)(sizeof PACK / sizeof PACK[0]);

    if (!charger.ok || charger.polls < 2 || charger_no_battery())
        return -1;
    if (mv >= PACK[0].mv)
        return 100;
    for (int i = 1; i < n; i++)
        if (mv >= PACK[i].mv)
            return PACK[i].pct + (PACK[i - 1].pct - PACK[i].pct) * (mv - PACK[i].mv) /
                   (PACK[i - 1].mv - PACK[i].mv);
    return 0;
}

int charger_percent(void)
{
    return percent_of(charger.vbat_mv);
}

int charger_percent_shown(void)
{
    return percent_of(rest_mv);
}

void charger_line(char *out, int size, int an7, int an7_mv)
{
    static const char *const from[] = { "on the battery", "USB in", "DC in" };

    /* the charger's raw figure is 64 mV a step from 2880 mV, rounded down */
    format(out, size, "battery: AN7 %d = %d mV; charger %d = %d mV, out %d mA, in %d mA; %d %% now, "
           "%d %% shown (from %d mV); %s, %s, %s", an7, an7_mv, (charger.vbat_mv - 2880) / 64, charger.vbat_mv,
           charger.idchg_ma, charger.ichg_ma, charger_percent(), charger_percent_shown(), rest_mv,
           from[charger_power()], charger.transmitting ? "transmitting" : "receiving",
           charger.charging ? "charging" : "not charging");
}

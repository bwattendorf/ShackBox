/* apps/kit/kit_status.c: a card app's status bar shows the real battery
 * and, when the app has Wi-Fi, the module's state (not a hardcoded "--"
 * and no sign as before). The charger and Wi-Fi are stubbed here; the
 * test checks that kit_status_battery/kit_status_net put their readings
 * into the ui_status the status bar draws.
 *
 *  - batt_pct follows the charger's reading, so an app shows a charge, not
 *    "--", once the charger has been polled (app_kit polls it a second).
 *  - the power source maps to UI_PWR_*.
 *  - batt_dim blinks only at 5 % and under, off the charger.
 *  - kit_status_net's weak default (an app with no Wi-Fi) is UI_WIFI_OFF,
 *    so nothing is drawn rather than guessed. */
#include "host.h"
#include "status_bar.h"
#include "../apps/kit/kit_status.c"

/* the charger, stubbed: the fields kit_status_battery reads */
struct charger_state charger;
static int stub_pct, stub_power, stub_none;

int charger_percent_shown(void) { return stub_pct; }
int charger_power(void) { return stub_power; }
int charger_no_battery(void) { return stub_none; }

/* settings: only batt_bars matters here */
static int stub_bars;
void settings_get(struct settings *s)
{
    *s = (struct settings){ 0 };
    s->batt_bars = (uint8_t)stub_bars;
}

int main(void)
{
    struct ui_status s;

    /* an app with no Wi-Fi (the weak kit_status_net): OFF, no bars, so the
       status bar draws no Wi-Fi sign rather than a guess */
    s = (struct ui_status){ 0 };
    s.wifi = UI_WIFI_CONNECTED;         /* not OFF, so a change is visible */
    s.wifi_bars = 3;
    kit_status_net(&s);
    CHECK_EQ(s.wifi, UI_WIFI_OFF);
    CHECK_EQ(s.wifi_bars, 0);

    /* no reading yet (the charger not polled): batt_pct < 0, drawn "--" */
    stub_pct = -1;
    stub_power = CHARGER_ON_BATTERY;
    stub_none = 0;
    charger.charging = 0;
    stub_bars = 0;
    s = (struct ui_status){ 0 };
    kit_status_battery(&s);
    CHECK(s.batt_pct < 0);              /* unknown */
    CHECK_EQ(s.power, UI_PWR_BATTERY);
    CHECK_EQ(s.batt_none, 0);

    /* the charger has a reading now (as app_kit's once-a-second poll gives
       it): the real charge shows, not "--"; on USB */
    stub_pct = 66;
    stub_power = CHARGER_ON_USB;
    stub_none = 0;
    charger.charging = 1;
    stub_bars = 1;
    s = (struct ui_status){ 0 };
    kit_status_battery(&s);
    CHECK_EQ(s.batt_pct, 66);           /* the charger's reading, not -1 */
    CHECK_EQ(s.power, UI_PWR_USB);
    CHECK_EQ(s.batt_charging, 1);
    CHECK_EQ(s.batt_bars, 1);           /* SET > Battery: four bars */
    CHECK_EQ(s.batt_none, 0);
    CHECK_EQ(s.batt_dim, 0);            /* not low, and charging */

    /* on DC */
    stub_power = CHARGER_ON_DC;
    s = (struct ui_status){ 0 };
    kit_status_battery(&s);
    CHECK_EQ(s.power, UI_PWR_DC);

    /* no battery seen: reported, drawn as a red cross */
    stub_pct = -1;
    stub_none = 1;
    stub_power = CHARGER_ON_USB;
    s = (struct ui_status){ 0 };
    kit_status_battery(&s);
    CHECK_EQ(s.batt_none, 1);

    /* low (<= 5 %) and not charging: the blink, from the clock's half-second */
    stub_pct = 3;
    stub_none = 0;
    stub_power = CHARGER_ON_BATTERY;
    charger.charging = 0;
    host_rtos_ticks = 0;                /* the first half-second: shown */
    s = (struct ui_status){ 0 };
    kit_status_battery(&s);
    CHECK_EQ(s.batt_dim, 0);
    host_rtos_ticks = 500;              /* the next: faint */
    s = (struct ui_status){ 0 };
    kit_status_battery(&s);
    CHECK_EQ(s.batt_dim, 1);
    charger.charging = 1;               /* charging: never blinks */
    s = (struct ui_status){ 0 };
    kit_status_battery(&s);
    CHECK_EQ(s.batt_dim, 0);

    return check_done("test_kit_status");
}

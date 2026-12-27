/* The battery and Wi-Fi of a card app's status bar: see kit_status.h */
#include "kit_status.h"
#include "FreeRTOS.h"
#include "task.h"
#include "charger.h"
#include "settings.h"
#include "status_bar.h"

/* as app/radio_ui.c's battery_state(): the charger's reading, which
 * app_kit.c polls once a second. charger_percent_shown() is < 0 (shown "--")
 * until it has a reading. */
void kit_status_battery(struct ui_status *s)
{
    struct settings set;
    int p = charger_percent_shown(), pw = charger_power();

    settings_get(&set);
    s->batt_pct = p;
    s->batt_none = charger_no_battery();
    s->batt_charging = charger.charging;
    s->batt_bars = set.batt_bars;
    s->batt_dim = p >= 0 && p <= 5 && !charger.charging &&
                  (xTaskGetTickCount() / pdMS_TO_TICKS(500)) % 2;
    s->power = pw == CHARGER_ON_DC ? UI_PWR_DC : pw == CHARGER_ON_USB ? UI_PWR_USB : UI_PWR_BATTERY;
}

/* an app with no Wi-Fi task (it did not link apps/kit/kit_wifi.c): nothing
 * shown. kit_wifi.c gives the strong version from the module's state. */
__attribute__((weak)) void kit_status_net(struct ui_status *s)
{
    s->wifi = UI_WIFI_OFF;
    s->wifi_bars = 0;
}

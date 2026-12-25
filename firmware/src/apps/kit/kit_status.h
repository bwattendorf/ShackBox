/* The battery and Wi-Fi parts of a card app's status bar (kit_status.c).
 *
 * A card app draws the same status bar as ShackBox's main screen
 * (ui/status_bar.h). ShackBox (app/radio_ui.c) fills its battery from the
 * charger (drivers/charger.h, which main.c polls once a second) and its
 * Wi-Fi from the module (wifi/wifi.c). A card app has the same two, so it
 * shows them the same way, through these two helpers:
 *
 *  - kit_status_battery reads the charger. app_kit.c now polls the charger
 *    once a second, as main.c does, so charger_percent() has a reading.
 *  - kit_status_net reads the Wi-Fi module when the app links it
 *    (apps/kit/kit_wifi.c gives the strong version). An app that has no
 *    Wi-Fi links only this file's weak default, which reports Wi-Fi OFF,
 *    so nothing is drawn rather than a guess. */
#ifndef KIT_STATUS_H
#define KIT_STATUS_H

struct ui_status;                       /* ui/status_bar.h */

/* Fill @s's battery fields (batt_pct, batt_none, batt_charging, batt_bars,
 * batt_dim, power) from the charger. batt_pct is < 0 until the charger has
 * a reading (no battery, or no poll yet), drawn as "--". */
void kit_status_battery(struct ui_status *s);

/* Fill @s's Wi-Fi fields (wifi, wifi_bars). The weak default leaves them
 * UI_WIFI_OFF; kit_wifi.c, linked only for a Wi-Fi app, overrides it with
 * the module's real state. */
void kit_status_net(struct ui_status *s);

#endif

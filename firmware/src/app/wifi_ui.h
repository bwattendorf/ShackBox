/* The WLAN SET page (wifi_ui.c), SET > WLAN Set: Wi-Fi as a station
 * (wifi.h).
 *
 *                           WLAN SET
 *   WLAN          [ OFF | ON ]
 *   Status        Connected  -52 dBm           [ SAVED ]
 *   SSID          MyHome                       [ SCAN ]
 *   Password      ********                     [ EDIT ]
 *   IP Address    192.168.1.57 (DHCP)
 *   MAC Address   00:11:22:33:44:55
 *   Console       port 7050
 *   Root certificates  OFF                    [ CHANGE ]
 *   joined MyHome                               [ return ]
 *
 * OFF / ON is the switch, kept in WIFI.TXT. SCAN lists the networks
 * heard, strongest first, a lock on those with a password: one touched
 * asks for its password on the keyboard (none for an open one) and is
 * joined; one saved already is joined without asking. EDIT shows the
 * password saved, as stars (SHOW, by hand on the radio, spells it); an OK
 * with nothing in the field keeps the one saved. SAVED lists the networks
 * the radio knows (wifi.h): a name touched is joined, EDIT its password,
 * FORGET (twice) takes it off, ADD types one. A touch on the SSID types a
 * network's name (a hidden one). The bottom line is the last thing that
 * happened. Root certificates (wifi_roots.h; settings.h wifi_roots, OFF by
 * default): CHANGE opens what it does, with its OFF / ON. EXIT closes the list or the keyboard first. */
#ifndef WIFI_UI_H
#define WIFI_UI_H

#include "lvgl.h"

/* the page's contents in @root (under its title bar, @top high); @exit is
 * called by the return key */
void wifi_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void wifi_ui_update(void);              /* often, while it is open */
void wifi_ui_closed(void);              /* @root deleted */
int wifi_ui_back(void);
/* 1 while the keyboard is open for a password: main.c then logs no touch
 * and no key (their places would spell it out) */
int wifi_ui_typing_secret(void);                 /* EXIT: 1 if it closed the list or the keyboard */

#endif

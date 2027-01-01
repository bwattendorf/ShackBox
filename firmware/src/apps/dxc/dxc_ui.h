/* MENU > MAPS > DX CLUSTER (dxc_ui.c, dxc_net.h): DX spots from a
 * telnet cluster over Wi-Fi, newest first, with the band/mode/continent
 * filters and the solar indices. OFF by default: nothing connects until
 * the operator types a server in SETUP and presses CONNECT, and the page
 * says plainly that their call is sent as the login. A row TUNEs the
 * receiver to the spot (receive only; it never keys). Receive only: the
 * only byte ever sent is the login line. */
#ifndef DXC_UI_H
#define DXC_UI_H

#include "lvgl.h"

void dxc_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void dxc_ui_update(void);
void dxc_ui_closed(void);
int dxc_ui_back(void);                  /* EXIT: 1 if the SETUP view closed first */
void dxc_ui_setup(void);                /* the page on its SETUP view (kit_page.h setup) */
int dxc_ui_in_setup(void);              /* 1 while it is shown */
const char *dxc_ui_page_name(void);     /* "DX CLUSTER" / "DXC SETUP" for the self-test */

#endif

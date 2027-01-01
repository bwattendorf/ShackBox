/* PACKET > MESHCORE's page (mesh_ui.c, a kit page): the messages of a
 * MeshCore mesh through the operator's own LoRa board on their network
 * (docs/MESHCORE.md), its channels and nodes, and a line to write. The board
 * does the radio work; the IC-705 sends nothing on the air. */
#ifndef MESH_UI_H
#define MESH_UI_H

#include "lvgl.h"

void meshcore_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void meshcore_ui_update(void);
void meshcore_ui_closed(void);
int meshcore_ui_back(void);                 /* 1: something on the page closed */
void meshcore_ui_setup(void);               /* the page on its SETUP view (kit_page.h setup) */
int meshcore_ui_in_setup(void);             /* 1 while it is shown */
const char *meshcore_ui_page_name(void);
/* the console: an address as typed (1 good); @text to the place chosen (1 taken) */
int meshcore_ui_address(const char *typed);
int meshcore_ui_say(const char *text);
void meshcore_ui_connect(int on);

#endif

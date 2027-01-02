/* MENU > DV > NET VOICE (net_voice_ui.c): one easy place to pick a
 * voice network and a room, listen, and see who is talking. It is a front
 * door over ShackBox's own engines (app/hotspot.c, app/nt.c): it adds no
 * network of its own, opens no socket, and has no transmit key. LINK plays
 * the network on the speaker. It is the hotspot's one link: with its RF TX on
 * (SETUP's, or LIVE's START while LINK stays on) a room touched here goes on
 * the air as well, with no question asked, and the page says so. TALK is
 * Network Terminal's (nt.h), with its lock, and this only shows its state
 * and never unlocks it. The saved rooms are NET VOICE's own card file
 * (NETVOICE.TXT); the rest comes from hotspot_status/nt_status and the
 * core (app/net_voice.c). docs/NET_VOICE.md. */
#ifndef NET_VOICE_UI_H
#define NET_VOICE_UI_H

#include "lvgl.h"

void net_voice_ui_build(lv_obj_t *root, int top, void (*exit)(void));
void net_voice_ui_update(void);         /* the gui task, every pass */
void net_voice_ui_closed(void);         /* the page gone: its card buffer let go */
int net_voice_ui_back(void);            /* EXIT: 1 if a view of its own closed first */
/* the page, just built, on AllStar's SETUP, or EchoLink's (@echolink): SET >
 * App Settings and DV's SETTINGS (menu_nav.h); and whether it is still
 * going there or on it: the menu leaves the page when that SETUP closes */
void net_voice_ui_setup(int echolink);
int net_voice_ui_in_setup(void);

#endif

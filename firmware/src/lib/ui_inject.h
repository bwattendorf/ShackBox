/* Inputs as if from the panel, for testing without a hand on the radio
 * (ui_inject.c): the console's "ui touch|key|dial" and the web page's
 * controls put them in a ring, the gui task takes them with the real ones.
 * Shared by APP.BIN (app/ui_cmd.c, main.c) and every card app (the kit,
 * apps/kit/kit_ui.c and app_kit.c), so a test drives both the same way
 * (docs/APP_PLATFORM.md "ui in apps").
 *
 * Two tasks put (the remote task's console, the Wi-Fi task's web page),
 * one takes (the gui task). An event put while the ring is full is
 * dropped: the gui task is not taking them. */
#ifndef UI_INJECT_H
#define UI_INJECT_H

#include "input.h"

#define UI_INJECT_N 16                  /* events waiting at most */

/* any task: one event (input.h) */
void ui_inject_put(int type, int id, int value, int x, int y);
/* the gui task: the next event into *@e, 1; 0 none */
int ui_inject_get(struct input_event *e);
/* a key's or dial's name as typed against @name: case ignored, '_' for a
 * space ("MULTI_push"); 1 the same */
int ui_inject_same_name(const char *typed, const char *name);
/* the console's words after "ui": "touch X Y [MS]" (MS: held that long,
 * at most 5000), "key NAME" (down then up), "dial NAME STEPS" (STEPS may
 * be negative). 1 if it was one and is put, 0 if not one (nothing put) */
int ui_inject_cmd(int argc, char **argv);
/* a control from the web page (wifi/web.h), the Wi-Fi task: "touch
 * down|move|up X Y" (the panel's touch as it goes), "key NAME", "dial NAME
 * STEPS"; 1 put, 0 not one. @line is cut into words in place. */
int ui_remote_input(char *line);

/* the key @name goes down (@down 1) or up (0): 0 no such key */
int ui_inject_key(const char *name, int down);

#endif

/* The console's "ui" in a card app (kit_ui.c; docs/APP_PLATFORM.md "ui in
 * apps"), so that the screen self-test can drive an app as it drives
 * ShackBox and never takes an app for a crashed APP.BIN:
 *
 *   ui touch X Y [MS] | key NAME | dial NAME N
 *                     inputs as the panel's (lib/ui_inject.h, the same
 *                     code as APP.BIN's), taken by the kit's gui task
 *   ui page           "page NAME": the app's page or view (app_def.page_name,
 *                     else its name: "page CWSKIM")
 *   ui open [NAME]    the app's view NAME (app_def.ui_open); an app with
 *                     no views answers "MENU 1 ..." as APP.BIN's list
 *                     starts, so the self-test's has_open() still works
 *   ui ANYTHING ELSE  "ui: in app NAME" (main, debug, reload, warn ... are
 *                     ShackBox's screens, not an app's)
 *
 * The remote task. Nothing here draws, transmits or changes a setting. */
#ifndef KIT_UI_H
#define KIT_UI_H

/* the "ui" command's run (remote.h struct remote_command): CMD_OK or CMD_USAGE */
int kit_ui_cmd(int argc, char **argv);

#endif

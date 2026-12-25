/* The console's "ui" in a card app: see kit_ui.h */
#include "app_kit.h"
#include "kit_ui.h"
#include "lib.h"
#include "remote.h"
#include "ui_inject.h"

static const char *app_name(void)
{
    return app_def.name && app_def.name[0] ? app_def.name : "APP";
}

int kit_ui_cmd(int argc, char **argv)
{
    if (argc < 1)
        return CMD_USAGE;
    if (same_text(argv[0], "touch") || same_text(argv[0], "key") || same_text(argv[0], "dial")) {
        if (!ui_inject_cmd(argc, argv))
            return CMD_USAGE;
        say("ok\n");
        return CMD_OK;
    }
    if (same_text(argv[0], "page") && argc == 1) {
        const char *p = app_def.page_name ? app_def.page_name() : 0;

        say("page %s\n", p && p[0] ? p : app_name());
        return CMD_OK;
    }
    if (same_text(argv[0], "open")) {
        char name[40];
        int n = 0;

        name[0] = 0;
        for (int i = 1; i < argc && n < (int)sizeof name - 1; i++)  /* "ui open DX MAP": the words again */
            n += format(name + n, (int)sizeof name - n, "%s%s", i > 1 ? " " : "", argv[i]);
        if (!app_def.ui_open) {
            if (!name[0])
                say("MENU 1 (none here: %s is a card app with no views; EXIT goes back to ShackBox)\n",
                    app_name());
            else
                say("unknown page: %s is a card app with no views (EXIT goes back to ShackBox)\n", app_name());
            return CMD_OK;
        }
        if (app_def.ui_open(name)) {
            if (name[0])
                say("ok\n");
        } else {
            say("unknown page; %s's views:\n", app_name());
            app_def.ui_open("");
        }
        return CMD_OK;
    }
    say("ui: in app %s\n", app_name());
    return CMD_OK;
}

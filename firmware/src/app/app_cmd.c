/* The console's "app": see app_cmd.h */
#include "FreeRTOS.h"
#include "task.h"
#include "app_cmd.h"
#include "apps.h"
#include "band_cmd.h"
#include "gps.h"
#include "lib.h"
#include "menu_nav.h"
#include "menu_ui.h"
#include "preset.h"
#include "radio.h"
#include "remote.h"
#include "timeset.h"
#include "utc_clock.h"

static int no_key(const char *name)
{
    return -1;                          /* a frequency only, not a band key's name */
}

const char *app_cmd_parse(int argc, char **argv, int (*can)(uint32_t hz), int (*ok)(int mode, uint32_t hz),
                          char file[APP_FILE_MAX + 1], struct launch_in *in)
{
    struct band_cmd_radio r = { no_key, can, 0 };
    unsigned n = strlen(argv[0]), at = 1;

    launch_in_init(in);
    in->source = LAUNCH_SRC_CONSOLE;
    if (n + 4 > APP_FILE_MAX)
        return "not an app's name";
    for (unsigned i = 0; i < n; i++)
        file[i] = argv[0][i] >= 'a' && argv[0][i] <= 'z' ? argv[0][i] - 32 : argv[0][i];
    memcpy(file + n, ".BIN", 5);
    if (!app_image_name_ok(file))
        return "not an app's name";
    if (at < (unsigned)argc && !strchr(argv[at], '=')) {
        uint32_t hz = 0;
        int res = band_cmd(argv[at++], &r, &hz);

        if (res != BANDC_HZ)
            return res == BANDC_RANGE ? "the receiver does not cover that frequency" : "not a frequency";
        in->has_tune = 1;
        in->tune.hz = hz;
        if (at < (unsigned)argc && !strchr(argv[at], '=')) {
            int m = 0;

            while (m < RADIO_FDV && !same_text(argv[at], preset_mode_name(m)))
                m++;
            if (m == RADIO_FDV || !ok(m, hz))
                return m == RADIO_FDV ? "not a mode's name" : "not that mode on that frequency";
            in->tune.mode = (uint8_t)(m + 1);
            at++;
        }
    }
    for (; at < (unsigned)argc; at++)
        if (launch_in_add_arg(in, argv[at]))
            return "an argument is KEY=VALUE, no spaces";
    return 0;
}

static void list(void)
{
    static struct apps_entry e[APPS_MAX];
    int n = apps_list(e, APPS_MAX);

    if (apps_state() == APPS_IDLE)
        apps_scan();
    if (!n) {
        say("no apps listed yet (the card is read now: \"app\" again)\n");
        return;
    }
    for (int i = 0; i < n; i++)
        say("%12s %s %s%s%s%s\n", e[i].file, e[i].name, e[i].version, e[i].maker[0] ? " by " : "", e[i].maker,
            e[i].why ? e[i].why : "");
}

int cmd_app(int argc, char **argv)
{
    static struct launch_in in;
    char file[APP_FILE_MAX + 1];
    const char *why;
    int digi;

    if (!argc) {
        list();
        return CMD_OK;
    }
    if ((why = app_cmd_parse(argc, argv, radio_can_tune, radio_mode_ok, file, &in))) {
        fail("%s", why);
        return CMD_OK;
    }
    if (!remote_may_leave("app"))
        return CMD_OK;
    if (apps_asks(file))
        say("somebody controls the radio over the network: %s ends that until it is left at the radio. "
            "The same command again within 30 s starts it\n", file);
    if (apps_start_with(file, radio.hz, radio.mode, menu_nav_find(menu_ui_page(), &digi),
                        utc_clock_unix(), &in))
        fail("busy: an app is starting already");
    else
        say("starting %s (the screen says if it cannot)\n", file);
    return CMD_OK;
}

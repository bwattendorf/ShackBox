/* DXC.BIN: MENU > MAPS > DX CLUSTER, a card app on the kit's page
 * (apps/kit/kit_page.h, docs/APP_PLATFORM.md): DX spots from a telnet
 * cluster over the kit's Wi-Fi (kit_wifi.h), parsed by the DX cluster
 * library (shackbox_dxc.h). OFF by default: nothing connects until the
 * operator types a server and presses CONNECT. What is sent: the login line
 * (the operator's own call), which the page says plainly, and SPOT ME's one
 * line (dxc_act.h), OFF by default, shown and confirmed each time. Nothing
 * goes on the air. */
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "cfg_file.h"
#include "dxc_net.h"
#include "dxc_ui.h"
#include "kit_page.h"
#include "kit_wifi.h"
#include "lang.h"
#include "lib.h"
#include "remote.h"

/* the leading non-negative integer of @s, 0 if none */
static int int_arg(const char *s)
{
    int v = 0;

    for (; s && *s >= '0' && *s <= '9'; s++)
        v = v * 10 + (*s - '0');
    return v;
}

static int cmd_dxc(int argc, char **argv)
{
    uint32_t ms = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
    struct dxc_status s;

    if (argc >= 1 && !strcmp(argv[0], "feed")) {
        char line[260];
        int n = 0;

        for (int i = 1; i < argc && n < (int)sizeof line - 3; i++) {
            if (i > 1 && n < (int)sizeof line - 3)
                line[n++] = ' ';
            for (int j = 0; argv[i][j] && n < (int)sizeof line - 3; j++)
                line[n++] = argv[i][j];
        }
        line[n++] = '\n';
        say("DXC: fed one line, %d spot(s) added (receive only; nothing sent)\n",
            dxc_net_feed_text(line, n, ms));
        return CMD_OK;
    }
    if (argc >= 1 && !strcmp(argv[0], "worked")) {    /* a needed-mark test aid */
        int dxcc = argc >= 2 ? int_arg(argv[1]) : 0;
        int band = argc >= 3 ? int_arg(argv[2]) : 0xFF;
        int mode = argc >= 4 ? int_arg(argv[3]) : 0;

        if (dxcc <= 0)
            return CMD_USAGE;
        dxc_net_worked_add((uint16_t)dxcc, (uint8_t)band, mode);
        say("DXC: worked entity %d added\n", dxcc);
        return CMD_OK;
    }
    if (argc)
        return CMD_USAGE;
    dxc_net_status(&s);
    say("DXC: state %d, %d spot(s) (%d shown), %u KB\n",
        s.state, s.spots, s.shown, (unsigned)(s.rx_bytes / 1024u));
    if (s.solar_valid)
        say("  solar: SFI %d A %d K %d\n", (int)s.solar.sfi, (int)s.solar.a, (int)s.solar.k);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "dxc", "[feed TEXT | worked DXCC [BAND [MODE]]]", 0,
      "DX CLUSTER: state; feed a line to the parser; mark an entity worked (receive only)", cmd_dxc },
    { "wifi", "", 0, "Wi-Fi's state (set it in ShackBox)", kit_wifi_cmd },
};

static const struct kit_page page = {
    .title = STR_NAV_DIGI_DXC,
    .build = dxc_ui_build,
    .update = dxc_ui_update,
    .closed = dxc_ui_closed,
    .back = dxc_ui_back,
    .setup = dxc_ui_setup,              /* SET > App Settings > DX CLUSTER */
    .in_setup = dxc_ui_in_setup,
};

/* going back: the link closed, then Wi-Fi stopped */
static void leaving(void)
{
    dxc_net_disconnect();
    kit_wifi_leave();
}

const struct app_def app_def = {
    .name = "DXC",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = kit_wifi_start,
    .card_ready = kit_wifi_card,
    .card_poll = cfg_file_poll,         /* DXC.TXT read and written */
    .leaving = leaving,
    .switching_off = kit_wifi_off,
    .page_name = dxc_ui_page_name,
    .shell = &kit_page_shell,
    .page = &page,
};

/* MESHCORE.BIN: PACKET > MESHCORE, a card app on the kit's page
 * (apps/kit/kit_page.h): the messages of a MeshCore mesh through a LoRa
 * board of the operator's own on the same network (docs/MESHCORE.md). OFF
 * until the operator types the board's address and presses CONNECT (or sets
 * AUTO). The IC-705 sends nothing on the air: the board does its own radio
 * work, in its own band. */
#include "app_kit.h"
#include "cfg_file.h"
#include "kit_page.h"
#include "kit_wifi.h"
#include "lang.h"
#include "lib.h"
#include "mesh_net.h"
#include "mesh_ui.h"
#include "remote.h"

static const struct kit_page page = {
    .title = STR_NAV_DIGI_MESH,
    .build = meshcore_ui_build,
    .update = meshcore_ui_update,
    .closed = meshcore_ui_closed,
    .back = meshcore_ui_back,
    .setup = meshcore_ui_setup,         /* SET > App Settings > MESHCORE */
    .in_setup = meshcore_ui_in_setup,
};

/* how it stands: never a message's text, which is somebody's */
static int cmd_mesh(int argc, char **argv)
{
    static const char *const names[] = { "off", "connecting", "connected", "closed by the board", "failed",
                                         "no answer", "not a MeshCore board", "no memory" };
    struct sbx_mesh_status s;

    (void)argv;
    if (argc)
        return CMD_USAGE;
    memset(&s, 0, sizeof s);
    if (mesh_net_work())
        sbx_mesh_status(mesh_net_work(), &s);
    say("MESHCORE: %s; %u messages, %u channels, %u nodes; nothing goes on the air from this radio\n",
        names[mesh_net_state()], (unsigned)s.messages, (unsigned)s.channels, (unsigned)s.nodes);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "mesh", "", 0, "MESHCORE: how the link to your LoRa board stands", cmd_mesh },
    { "wifi", "", 0, "Wi-Fi's state (set it in ShackBox)", kit_wifi_cmd },
};

static void leaving(void)
{
    mesh_net_disconnect();
    cfg_file_poll();                    /* the last messages, asked for as the page closed */
    kit_wifi_leave();
}

const struct app_def app_def = {
    .name = "MESHCORE",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .start = kit_wifi_start,
    .card_ready = kit_wifi_card,
    .card_poll = cfg_file_poll,
    .leaving = leaving,
    .switching_off = kit_wifi_off,
    .page_name = meshcore_ui_page_name,
    .shell = &kit_page_shell,
    .page = &page,
};

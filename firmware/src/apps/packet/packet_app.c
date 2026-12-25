/* PACKET.BIN: a packet monitor, ShackBox's page (packet_ui.c) as a card app
 * on the kit's page (apps/kit/kit_page.h, docs/APP_PLATFORM.md). It hears
 * 1200-baud AX.25, FX.25 and IL2P (shackbox_pktmon.h) and 9600-baud G3RUH
 * (shackbox_g3ruh.h) on the flat discriminator, shows each frame in the MON
 * view and groups the connected-mode links it sees into the LINKS view.
 *
 * Receive only: while the page listens every keying is refused (apps/kit/
 * kit_disc.h TXG_RX_PAGE). There is no transmit path here; an operator's own
 * transmitting terminal over several links (shackbox_axsw.h) is a separate
 * step (docs/cloud/b4-packet.md). The frames kept in RAM are gone at EXIT. */
#include "app_kit.h"
#include "kit_disc.h"
#include "kit_page.h"
#include "lang.h"
#include "packet_rx.h"
#include "packet_ui.h"
#include "remote.h"
#include "str_id.h"

static int cmd_packet(int argc, char **argv)
{
    struct pkt_rx_status s;

    (void)argv;
    if (argc)
        return CMD_USAGE;
    pkt_rx_status(&s);
    say("PACKET: %s, %lu baud; %lu frames (AX %lu, FX %lu, IL %lu, 9k6 %lu)\n",
        s.no_mem ? "no memory" : s.run ? "listening" : "off",
        (unsigned long)(s.baud == PKT_BAUD_9600 ? 9600 : 1200), (unsigned long)s.frames,
        (unsigned long)s.ax25, (unsigned long)s.fx25, (unsigned long)s.il2p, (unsigned long)s.g3ruh);
    say("  %lu repaired, %lu dropped; %lu samples, %lu lost, 9600 DCD %s; receive only, nothing is sent\n",
        (unsigned long)s.corrected, (unsigned long)s.dropped, (unsigned long)s.samples,
        (unsigned long)s.lost, s.g3ruh_dcd ? "yes" : "no");
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "packet", "", 0, "PACKET: the monitor's state (receive only)", cmd_packet },
};

static const struct kit_page page = {
    .title = STR_NAV_DIGI_PACKET,
    .build = packet_ui_build,
    .update = packet_ui_update,
    .closed = packet_ui_closed,
    .multi = packet_ui_multi,
    .back = packet_ui_back,
};

const struct app_def app_def = {
    .name = "PACKET",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .page_name = packet_ui_page_name,
    .keep_tune = 1,
    .shell = &kit_page_shell,
    .page = &page,
};

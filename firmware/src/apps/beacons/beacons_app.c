/* BEACONS.BIN: the NCDXF/IARU International Beacon Project monitor,
 * ShackBox's page (beacons_ui.c) as a card app on the kit's page
 * (apps/kit/kit_page.h, docs/APP_PLATFORM.md). Which of the 18 beacons is
 * on each of the five HF bands now, and the distance and bearing to each
 * from the operator's place. The schedule and geometry are the library's
 * (crates/ncdxf, shackbox_ncdxf.h). Receive only: nothing here keys or
 * transmits; TUNE sets the receive frequency through the kit, no more. */
#include "app_kit.h"
#include "beacons_ui.h"
#include "kit_page.h"
#include "lang.h"
#include "remote.h"
#include "shackbox_ncdxf.h"

static int cmd_beacons(int argc, char **argv)
{
    struct beacons_snap s;

    if (argc)
        return CMD_USAGE;
    beacons_snapshot(&s);
    if (!s.have_time) {
        say("BEACONS: waiting for UTC from the GPS; receive only\n");
        return CMD_OK;
    }
    say("BEACONS: UTC %s, slot %d/18, %ds in; %s\n", s.utc_str, s.slot + 1, s.secs,
        s.have_pos ? (s.from_fix ? "from the GPS fix" : "from the grid") : "no place: no distances");
    for (int b = 0; b < BEACONS_BANDS; b++) {
        if (s.band[b].have_geo)
            say("  %s %u kHz  %s (%s)  %u km  %u deg\n", sbx_ncdxf_band_name(b), (unsigned)s.band[b].khz,
                s.band[b].call, s.band[b].qth, (unsigned)s.band[b].dist_km, (unsigned)s.band[b].brg);
        else
            say("  %s %u kHz  %s (%s)\n", sbx_ncdxf_band_name(b), (unsigned)s.band[b].khz, s.band[b].call,
                s.band[b].qth);
    }
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "beacons", "", 0, "BEACONS: the NCDXF/IARU beacon on each band now (receive only)", cmd_beacons },
};

static const struct kit_page page = {
    .title = STR_NAV_DIGI_BEACONS,
    .build = beacons_ui_build,
    .update = beacons_ui_update,
    .closed = beacons_ui_closed,
    .multi = beacons_ui_dial,           /* choose the band */
};

const struct app_def app_def = {
    .name = "BEACONS",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .keep_tune = 1,                     /* leave the radio where TUNE put it */
    .shell = &kit_page_shell,
    .page = &page,
};

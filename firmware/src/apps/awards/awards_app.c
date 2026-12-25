/* AWARDS.BIN: MENU > DIGITAL > AWARDS, a card app on the kit's page
 * (apps/kit/kit_page.h, docs/APP_PLATFORM.md). It reads the radio's own
 * ADIF logs off the card and shows DXCC, WAS, VUCC, POTA and SOTA progress
 * (worked and confirmed, by band and mode, and what is still needed), and
 * writes an ADIF export of the contacts since the last one, for upload on
 * a PC. The log is only read; the export and its marker are the app's own
 * files. Nothing here keys, tunes or transmits. */
#include <string.h>

#include "app_kit.h"
#include "awards_ui.h"
#include "awards_work.h"
#include "kit_page.h"
#include "lang.h"
#include "remote.h"
#include "str_id.h"

static int cmd_awards(int argc, char **argv)
{
    struct aw_snap s;

    if (argc) {
        if (!strcmp(argv[0], "rescan")) {
            aw_rescan();
            say("AWARDS: reading the log again\n");
            return CMD_OK;
        }
        return CMD_USAGE;
    }
    aw_snap(&s);
    say("AWARDS: %s; %lu contacts counted, %lu not; %lu did not fit; %s\n",
        s.state == AW_DONE      ? "ready"
        : s.state == AW_READING ? "reading"
        : s.state == AW_NOLOG   ? "no log"
        : s.state == AW_NOMEM   ? "no memory"
                                : "error",
        (unsigned long)s.counted, (unsigned long)s.skipped, (unsigned long)s.overflow,
        s.have_table ? "a prefix table is loaded" : "no prefix table");
    say("  DXCC %lu, WAS %lu, VUCC %lu grids, POTA %lu parks, SOTA %lu summits; export: %lu new above #%lu; nothing is sent\n",
        (unsigned long)aw_core_dxcc_count(SBX_SLOT_MIXED, 0, 0),
        (unsigned long)aw_core_count(SBX_AWARD_WAS, SBX_SLOT_MIXED, 0),
        (unsigned long)0u,  /* VUCC is per band; the page shows it */
        (unsigned long)aw_core_count(SBX_AWARD_POTA_HUNTER, SBX_SLOT_MIXED, 0),
        (unsigned long)aw_core_count(SBX_AWARD_SOTA_CHASER, SBX_SLOT_MIXED, 0),
        (unsigned long)s.to_export, (unsigned long)s.marker);
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "awards", "[rescan]", 0, "AWARDS: the counts, or read the log again (receive only)", cmd_awards },
};

static int card_busy(void)
{
    return aw_busy();                   /* the export file still being written */
}

static const struct kit_page page = {
    .title = STR_NAV_DIGI_AWARDS,
    .build = awards_ui_build,
    .update = awards_ui_update,
    .closed = awards_ui_closed,
    .main_dial = awards_ui_main,
    .multi = awards_ui_multi,
    .back = awards_ui_back,
};

const struct app_def app_def = {
    .name = "AWARDS",
    .commands = commands,
    .n_commands = (int)(sizeof commands / sizeof commands[0]),
    .card_ready = aw_start,
    .card_poll = aw_poll,
    .card_busy = card_busy,
    .leaving = aw_leaving,
    .shell = &kit_page_shell,
    .page = &page,
};

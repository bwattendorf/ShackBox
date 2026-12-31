/* MENU > DIGITAL > APPS (apps.c, apps_ui.c; docs/APPS.md): the apps in
 * \IC-705\APPS, each checked whole (lib/app_image.h: the header, the app
 * block, every byte's CRC), and START, which hands the radio over to one
 * through BOOT.BIN; and, at ShackBox's start, the way back from one (the
 * hand-over, lib/handover.h: the frequency, mode and page left).
 *
 * The gui task asks (apps_scan, apps_start); the remote task, the card's
 * owner, does the work (apps_card_poll): nothing waits on the card. */
#ifndef APPS_H
#define APPS_H

#include <stdint.h>
#include "app_image.h"
#include "handover.h"
#include "launch.h"

#define APPS_MAX  64                    /* listed at most */
#define APPS_PART 4096                  /* the CRC read this much at a time */

struct apps_entry {
    char file[APP_FILE_MAX + 1];        /* "XARA.BIN" */
    char name[APP_TEXT_MAX + 1];        /* from its block; "" refused */
    char version[APP_TEXT_MAX + 1];
    uint32_t size;                      /* the file's bytes */
    uint32_t flags, knows;              /* APP_F_*, APP_K_* */
    char maker[SDK_MAKER_MAX + 1];      /* who made it, an app of the SDK's; "" one of ours, or an older file */
    const char *why;                    /* 0 good, else why it is refused */
};

enum { APPS_IDLE, APPS_SCANNING, APPS_LISTED, APPS_STARTING };

/* gui task: list the folder again. Its files are checked one a turn of the
 * remote task (a whole file's CRC each), so nothing else of the card's
 * waits for all of them; apps_list has those checked so far */
void apps_scan(void);
int apps_count(void);                   /* any task: how many those are */
/* The apps with a tile (app_tiles.h): their files looked for (names only)
 * when a menu page with such a tile opens; any task. apps_there: 1 on the
 * card, 0 not, -1 not looked yet, for table line @tile. apps_there_seq
 * changes when an answer did. */
void apps_look(void);
int apps_there(int tile);
unsigned apps_there_seq(void);
/* any task: APPS_*; the entries listed (a copy, @max at most): their number */
int apps_state(void);
int apps_list(struct apps_entry *out, int max);
/* gui task, START on @file: checked again by the remote task, then the
 * hand-over (@hz, @mode RADIO_*, @page enum page, @utc the time now in
 * Unix seconds or 0), the settings saved and BOOT.BIN started with it. 0
 * asked, -1 busy. If it cannot go, the remote task leaves why for
 * apps_note and ShackBox stays. */
int apps_start(const char *file, uint32_t hz, int mode, int page, uint32_t utc);
/* the same with what to tell the app (lib/launch.h: the arguments, a
 * frequency for a receiver); @in copied, 0 nothing. The console's "app"
 * comes this way too (app_cmd.h) */
int apps_start_with(const char *file, uint32_t hz, int mode, int page, uint32_t utc, const struct launch_in *in);
/* gui task: the last START's refusal, once ("" none); apps_not_there: the
 * file is not in the folder */
extern const char apps_not_there[];
/* the same, the first time an app is asked for while somebody controls the
 * radio over the network (the web page, the network console, TCI): no card
 * app has those, so it would end that until it is left at the radio (#226).
 * START on the same file again within APPS_SURE_MS is the yes. */
#define APPS_SURE_MS 30000
extern const char apps_ends_remote[];
/* any task: 1 if START on @file now would be answered so */
int apps_asks(const char *file);
const char *apps_note(void);
/* the remote task, every turn */
void apps_card_poll(void);

/* the check of one file in @dir (@size bytes as listed) into *@e: 0 good,
 * else why; reads its header, then all of it for the CRC. The remote
 * task (and the tests). */
const char *apps_check(uint32_t dir, const char *file, uint32_t size, struct apps_entry *e);

/* main(), before the tasks: the hand-over taken (and wiped); then any
 * task: 1 and *@h if ShackBox came back from an app */
void apps_back_take(void);
int apps_back(struct handover *h);
int apps_back_moved(void);              /* 1: it left the radio on another frequency than it found (kit_out_tuned) */
/* What the app handed back (lib/launch.h), taken with the hand-over: a
 * frequency it left the main receiver on is in apps_back's hand-over (if
 * the radio can tune there); its line for the screen here, once ("" none;
 * gui task); its log records go to \SHACKBOX\LOGS\APPLOG.ADI by
 * apps_card_poll, each checked (launch_adif_ok). Nothing it can hand back
 * touches Transmit, a power or a setting. */
const char *apps_back_msg(void);


#endif

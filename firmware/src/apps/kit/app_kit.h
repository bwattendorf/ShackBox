/* The base every ShackBox app is built on (docs/APPS.md): a program BOOT.BIN
 * starts in place of APP.BIN when ShackBox's MENU > DIGITAL > APPS asks
 * for it, with most of the radio's RAM to itself, and that goes back to
 * ShackBox when it is done.
 *
 * app_kit.c is the program's main() and its fixed tasks, as APP.BIN's
 * (app/main.c) but with nothing of ShackBox's pages:
 *
 *   gui     (priority 2)  LVGL, the LCD and its backlight, the panel's keys
 *                         and touch, handed to the app
 *   power   (priority 3)  the POWER key: held 1 s, the radio off
 *   remote  (priority 1)  USB, the console (the common commands and the
 *                         app's), the SD card, the watchdog
 *   dsp     (priority 1)  the FPGA and the DSP started as ShackBox starts
 *                         them, the radio on ShackBox's frequency, then
 *                         every 10 ms the radio, the scope's words (the
 *                         receive audio) and the app's own poll
 */
/* SDK: private */
/* The settings are read from the card as ShackBox left them (Max TX
 * Power, the time-out timer, the band plan's region, the FPGA's choice).
 * An app writes two things to them: AF GAIN, RF GAIN and SQL as the
 * operator left them, and, a ShackBox page, its page's own choices
 * (dig_cfg.h). Never the station, the power or a limit. Transmit and
 * TX on Test FPGA are not taken from the file (OFF and refused at every
 * start): they come with the hand-over (lib/handover.h, tx_enable.h), as
 * the operator left them in ShackBox, in RAM only and for that one start;
 * a power-on, or a hand-over without them, starts OFF and refused.
 *
 * Transmit only through gen_tx (gen_tx.h) and so radio_tx_ask and
 * tx_guard: the Transmit switch, the power cap, the band plan, the SWR
 * trip, the time-out timer and the watchdog hold in an app as in
 * ShackBox; each app's gen_tx kind has its own bench lock, 0 until its
 * bench check. */
/* SDK: public */
/* Going back (app_kit_exit, the app's EXIT key or the console's "exit"):
 * the app's leaving() (its work stopped, its files closed), the log to the
 * card, then BOOT.BIN starts APP.BIN at once (start_boot_home); ShackBox
 * comes back on the page, frequency and mode it left (lib/handover.h), or
 * where the app left the radio (keep_tune). What ShackBox told the app and
 * what it hands back: kit_launch.h.
 * A fault or a hang ends in BOOT.BIN's remote mode, as in ShackBox
 * (rtos/watchdog.c). */
/* SDK: private */
/* RAM (apps/kit/app.ld): the program from APP_KIT_LOAD up; what it does not
 * take below BOOT.BIN, the cached tail of BOOT.BIN's staging area and the
 * end of BOOT.BIN's megabyte are the app's own (app_kit_spans), for an
 * app that needs megabytes (XARA's modem). */
/* SDK: public */
#ifndef APP_KIT_H
#define APP_KIT_H

#include <stdint.h>
#include "input.h"
#include "lvgl.h"

#define APP_KIT_LOAD 0x20010400u        /* the image (its header 512 bytes below, board.h APP_MIN) */

struct remote_command;
struct kit_page;
struct kit_station_if;

/* The kit's look for an app that is a ShackBox page (kit_page.h,
 * kit_page_shell): taken by app_def.shell, so an app that draws its own
 * screen links none of it. The gui task but where said. */
struct kit_shell {
    void (*start)(void);                /* before the scheduler */
    void (*card)(void);                 /* the remote task: the settings read */
    void (*card_turn)(void);            /* ... every turn of its loop */
    void (*first)(lv_obj_t *scr);       /* the first frame */
    void (*pass)(void);                 /* every pass of the gui task's loop */
    void (*input)(const struct input_event *e);
};

/* What an app gives the base: every pointer may be 0 */
struct app_def {
    const char *name;                   /* "XARA": the console's banner and the log */
    const struct remote_command *commands;  /* the console's, besides the common ones */
    int n_commands;
    /* before the scheduler starts: the app's own tasks */
    void (*start)(void);
    /* the remote task, the card's owner: once the card is open and the
       settings read; then every turn of its loop */
    void (*card_ready)(void);
    void (*card_poll)(void);
    /* the gui task: the screen made once, on @scr; every 100 ms; an input
       (keys, dials, touch after LVGL has had it), 1 if taken */
    void (*gui_build)(lv_obj_t *scr);
    void (*gui_tick)(void);
    int (*input)(const struct input_event *e);
    /* the dsp task: once the radio runs (0 if the DSP did not start: the
       app is told by app_kit_radio_up() instead); every 10 ms after */
    void (*radio_up)(void);
    void (*radio_poll)(void);
    /* the dsp task, every 2 ms, for an app that reads the paddle
       (kit_paddle.h); quick */
    void (*radio_tick)(void);
    /* the radio task: each sample of the main receiver's audio, 16 kHz,
       while anything asks for it. An app uses kit_rx_audio instead
       (kit_radio.h), which asks, and names the receiver */
    void (*audio_sample)(int16_t s);
    /* the remote task, before BOOT.BIN starts again (going back, "boot",
       "restart"): the app's work stopped, its files closed */
    void (*leaving)(void);
    /* the power task, POWER held: before the radio goes off, for a part
       that has to be told first (Wi-Fi: kit_wifi_off); 3 s at most */
    void (*switching_off)(void);
    /* more lines for the console's "info" */
    void (*info)(void);
    /* the console's "ui page" (kit_ui.h, docs/APP_PLATFORM.md): the page or
       view the app shows now ("HAMCLOCK LOOKUP"); 0, or 0 returned: the
       app's name. Any task: a word kept by the gui task, nothing drawn */
    const char *(*page_name)(void);
    /* the console's "ui open NAME", the remote task: the app's view NAME
       asked for, as a touch on its key would (the gui task opens it: no
       LVGL here, nothing pressed on it); "": the names said. 1 asked (or
       said), 0 no such view. 0: the app has no views ("MENU 1") */
    int (*ui_open)(const char *name);
    /* 1: ShackBox comes back on the frequency and mode the app left the
       main receiver on (a page that tunes: NAVTEX, SAT); 0: where it was
       when it started the app (kit_launch.h kit_out_tuned) */
    int keep_tune;
    /* the remote task, going back: 1 while the app still has work that has
       to end first (a file being saved, a session's last ID on the air);
       waited for, at most busy_ms (0: KIT_BUSY_MS) */
    int (*card_busy)(void);
    uint32_t busy_ms;
    /* a ShackBox page as the app (kit_page.h): both, or neither */
    const struct kit_shell *shell;
    const struct kit_page *page;
    /* &kit_station (kit_station.h): the station page from any callsign;
       0: the app has none, and links none of it */
    const struct kit_station_if *station;
};
#define KIT_BUSY_MS 10000

/* the app's: one per program */
extern const struct app_def app_def;

/* any task: back to ShackBox (the remote task does it once the card is
 * free); returns at once */
void app_kit_exit(void);
/* 1 from app_kit_exit() until the program is left; 0 again if it could
 * not be (BOOT.BIN not loaded: still here) */
int app_kit_exiting(void);
/* 1 the radio runs, 0 not yet, -1 the DSP did not start */
int app_kit_radio_up(void);
/* the panel's last touch or key, task ms (the gui task's clock) */
uint32_t app_kit_now_ms(void);

/* SDK: private */
/* The RAM an app may have for itself, in spans: below BOOT.BIN past the
 * program, the cached tail of BOOT.BIN's staging area (while lent, the
 * console's put, get and load are refused: remote.h remote_stage_lent),
 * and the end of BOOT.BIN's megabyte when BOOT.BIN in RAM ends below it
 * (rtos/boot_gap.h). Lent once, for good: the first call gets them, any
 * later one none. The spans in @out (at most @max), how many. */
struct app_kit_span {
    uint8_t *at;
    uint32_t len;
    const char *what;
};
int app_kit_spans(struct app_kit_span *out, int max);

/* SDK: public */
/* the remote task, in app_def.leaving(): it waits, it does not hang (the
 * watchdog wants that task's word every 5 s; each wait there has its own end) */
void app_kit_waiting(void);

#endif

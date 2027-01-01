/* The screen simulator's own parts (docs/SIMULATOR.md) */
#ifndef SIM_H
#define SIM_H

#include <stddef.h>
#include <stdint.h>

extern uint32_t sim_ms;                 /* the clock, ms (sim_rtos.c) */
void sim_tasks_run(void);               /* each task whose time has come, to its next wait */

/* the fake radio (fake_radio.c) */
void sim_radio_start(void);             /* the dsp task's start: where the radio was left */
void sim_radio_poll(void);              /* every 10 ms, as the dsp task's loop */
void sim_dvpic(int on);                 /* PICTURE's SEND goes to sim/fake_pic_send.c, not to app/dv_send.c */
void sim_dvpic_talk(int on);            /* the PTT held meanwhile */
void sim_dvpic_poll(void);
void sim_swrtrip(void);                 /* the SWR trip's box, tx_guard itself not told */
int sim_audio_on(void);                 /* some page wants the receive audio */
/* what the made-up mode detector answers each six seconds it runs
 * (fake_modes.c): SBX_DET_* (-1 none), the signal's Hz, RTTY's shift */
void sim_detect(int code, int hz, int shift);
/* a hidden transmitter where the radio is tuned now, at @lat, @lon
 * (degrees), for MENU > FIELD > FOX; @on 0: gone */
void sim_fox(int on, double lat, double lon);
/* the squelch open only on @n frequencies (Hz, as tuned), for SCAN >
 * SCANNER; @n -1: open everywhere, as before (the script's "busy") */
void sim_busy(int n, const uint32_t *hz);
/* a digital call being received (the script's "dvcall"): from @src to
 * @dst, a talkgroup if @group, flagged encrypted if @crypt; @on 0 none */
void sim_dvcall(int on, uint32_t src, uint32_t dst, int group, int crypt);
/* ... a call to this radio's own call or ID, which it sets (the script's
 * "callme"): @mode CALL_*, @from a call sign or an ID, as the mode has */
void sim_callme(int mode, const char *from, int crypt, int net);
void sim_heard(int mode, const char *from, const char *to, const char *msg, int net);

/* the fake hardware (fake_hw.c) */
extern int sim_card_lang;               /* -l: the card's LANG.TXT chosen (SET > Display > Language) */
void sim_choose_lang(void);             /* ... into the settings, once they are read */
extern int sim_verbose;                 /* say(), fail(), the log onto stderr */
void sim_card_present(int in);
void sim_set_utc(int64_t unix_s);       /* the UTC time now, seconds since 1970 */
void sim_set_position(int32_t lat_e6, int32_t lon_e6);
void sim_clock_chip(int state, int32_t off);    /* 0 well, UTC + @off seconds; 1 lost its time; 2 no answer */
void sim_hw_poll(void);                 /* every 100 ms: the GPS's second */
void sim_sub_region(int letter);        /* the sub-CPU's region letter, 0: it never reports */

/* the canned decodes (fake_modes.c): a sample of the 16 kHz receive audio,
 * @utc_ms the UTC ms of the day (-1 unknown) */
int16_t sim_audio_sample(uint32_t n, int utc_ms);

/* the main loop (sim_main.c) */
extern uint16_t *sim_fb;                /* the frame buffer, RGB565, LCD_W x LCD_H */
void sim_step(void);                    /* 5 ms of the radio */
void sim_run(uint32_t ms);              /* that many ms of it */
int sim_command(char *line);            /* a script line: 0, or -1 (said why) */
int sim_shot(const char *name);         /* a PNG into the output folder: 0, or -1 */
/* the script's "fit" (fit.c): keys off the screen, texts covered; the
 * faults said on stdout, their number returned */
int sim_fit(void);
int sim_fit_all(void);                  /* fit.c: every object, for a flat card-app screen */
/* "fit text" too: a text cut off, by its own box or the one it is in */
int sim_fit_text(void);
void sim_fit_dots(void);                 /* "fit dots": the texts cut with dots */
void sim_texts(void);                    /* "texts": what the screen says, a line each */
/* the script's "cptexts [SHOT]" (cp_texts.c): every message of the code
 * plug's, as long as it gets, in a note's box and on the CODE PLUG page
 * (open it first), each checked with sim_fit_text; with SHOT, a picture of
 * each, SHOT-NAME-note.png and SHOT-NAME-page.png */
void sim_cp_texts(const char *shot);
int sim_cp_channel(int n);              /* a made-up channel picked, 1..3; -1 not */

/* both simulators' (sim_common.c) */
extern char sim_out[512];               /* where the shots go */
void sim_card_load(const char *dir, const char *root);  /* the card from the folder @dir */
int sim_split(char *s, char **argv, int max);
int sim_common(int argc, char **argv);  /* a script line: 0, -1, or 1 not one of the common ones */
int sim_script(const char *file);       /* a script run: 0, or -1 */
void sim_root(char *root, size_t n);    /* the repository's firmware folder */
void sim_mkdirs(const char *dir);
int16_t sim_next_sample(uint32_t i, int32_t utc);       /* the receive audio: the script's file, else made up */

/* PNG of the frame buffer (png.c): 0, or -1 */
int sim_png_write(const char *file, const uint16_t *fb, int w, int h);

/* the window (sdl_window.c, with SDL2): until it is closed */
int sim_window(int scale);

#endif

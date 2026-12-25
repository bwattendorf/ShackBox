/* The screen simulator's own parts (docs/SIMULATOR.md) */
#ifndef SIM_H
#define SIM_H

#include <stdint.h>

extern uint32_t sim_ms;                 /* the clock, ms (sim_rtos.c) */
void sim_tasks_run(void);               /* each task whose time has come, to its next wait */

/* the fake radio (fake_radio.c) */
void sim_radio_start(void);             /* the dsp task's start: where the radio was left */
void sim_radio_poll(void);              /* every 10 ms, as the dsp task's loop */
int sim_audio_on(void);                 /* some page wants the receive audio */
/* what the made-up mode detector answers each six seconds it runs
 * (fake_modes.c): SBX_DET_* (-1 none), the signal's Hz, RTTY's shift */
void sim_detect(int code, int hz, int shift);
/* a hidden transmitter where the radio is tuned now, at @lat, @lon
 * (degrees), for MENU > DIGITAL > FOX; @on 0: gone */
void sim_fox(int on, double lat, double lon);
/* the squelch open only on @n frequencies (Hz, as tuned), for SCAN >
 * SCANNER; @n -1: open everywhere, as before (the script's "busy") */
void sim_busy(int n, const uint32_t *hz);
/* a digital call being received (the script's "dvcall"): from @src to
 * @dst, a talkgroup if @group, flagged encrypted if @crypt; @on 0 none */
void sim_dvcall(int on, uint32_t src, uint32_t dst, int group, int crypt);

/* the simulator as another radio (sim_9700.c); the IC-705 unless -r */
struct radio_desc;
extern const struct radio_desc *sim_desc, radio_desc_ic9700;
int sim_is_9700(void);
int sim_9700_band(uint32_t hz);         /* the band record to show for @hz; -1 none */
int sim_9700_taken(uint32_t hz);        /* the other receiver is on that band */
int sim_9700_key(const char *typed, int hold, int *key);
int sim_9700_rx(int argc, char **argv);
void sim_9700_start(void);
void sim_9700_poll(void);

/* the fake hardware (fake_hw.c) */
extern int sim_verbose;                 /* say(), fail(), the log onto stderr */
void sim_card_present(int in);
void sim_set_utc(int64_t unix_s);       /* the UTC time now, seconds since 1970 */
void sim_set_position(int32_t lat_e6, int32_t lon_e6);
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

/* PNG of the frame buffer (png.c): 0, or -1 */
int sim_png_write(const char *file, const uint16_t *fb, int w, int h);

/* the window (sdl_window.c, with SDL2): until it is closed */
int sim_window(int scale);

#endif

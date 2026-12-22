/* CW for ShackBox, in Rust (shackbox-modes, crates/shackbox-ffi/src/cw_if.rs).
 * Call from the task that runs the modes, never from an interrupt. No
 * float or double by value (soft-float caller, hard-float library). */
#ifndef SHACKBOX_CW_H
#define SHACKBOX_CW_H

#ifdef __cplusplus
extern "C" {
#endif

/* ---- keyer ---- */
void sbx_cw_set_speed(int wpm, int char_wpm, int weight);  /* 5..60, Farnsworth, 25..75 */
int  sbx_cw_send(const char *text);    /* bytes queued, or -1; "<AR>" prosigns */
int  sbx_cw_busy(void);                /* 1 while text is queued or going out */
void sbx_cw_abort(void);               /* key up now, drop the queue */
int  sbx_cw_tick(void);                /* call every 1 ms; 1 = key down, 0 = up */
void sbx_cw_set_hang_ms(int ms);       /* T/R hang time after the last mark, default 200 */
int  sbx_cw_ptt(void);                 /* 1 = hold transmit (key down, text going out, or hang time) */

/* ---- decoder ---- */
typedef void (*sbx_cw_text_cb)(const char *text);
void sbx_cw_rx_use_matched(int on);   /* 0 default (Goertzel), !=0 matched filter;
                                         takes effect at the next rx_start */
void sbx_cw_rx_start(int sample_rate, int pitch_hz);   /* e.g. 8000, 700 */
void sbx_cw_rx_samples(const short *x, int n);
void sbx_cw_on_text(sbx_cw_text_cb cb);   /* '*' unknown pattern, ' ' word gap */
int  sbx_cw_rx_wpm(void);                  /* sender's speed as judged */

/* ---- sidetone: text to keyed sine audio for the SPEAKER only ----
 * Receive-side audio (e.g. the start-up "MERRY CHRISTMAS 73"). Its own
 * state: it never touches the keyer above, a key line, PTT or tx_guard. */
int  sbx_cw_sidetone_start(int sample_rate, int pitch_hz, int wpm, int level);
                                /* 8000/12000/16000/24000/48000 Hz, 200..1500 Hz,
                                   5..60 WPM, peak 0..32767; 0 ok, -1 bad rate */
void sbx_cw_sidetone_set_rise_ms(int ms);   /* edge time 0..20 ms, default 5 */
/* Trainer timing for text queued after it: wpm 5..60, char_wpm wpm..60
 * (Farnsworth), weight 25..75, extra dits between characters 0..42 and
 * words 0..98. 0, or -1 (nothing changed) out of range / not started. */
int  sbx_cw_sidetone_set_timing(int wpm, int char_wpm, int weight,
                                int extra_char_dits, int extra_word_dits);
int  sbx_cw_sidetone_send(const char *text); /* bytes queued, or -1 */
int  sbx_cw_sidetone_read(short *out, int n);/* samples before quiet (n while
                                               sounding, 0 idle), rest zero */
int  sbx_cw_sidetone_busy(void);             /* 1 while queued or sounding */
void sbx_cw_sidetone_stop(void);             /* drop the queue, fade out */

#ifdef __cplusplus
}
#endif
#endif

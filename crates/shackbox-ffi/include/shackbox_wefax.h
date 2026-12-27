/* WEFAX: HF weather fax (radiofax).
 *
 * Receive: 12 kHz audio from an SSB (USB) receiver tuned 1.9 kHz below the
 * station's published frequency (sbx_audio_add(12000, ...) feeds it), a
 * callback per chart line out. The receiver waits for a start tone (300 Hz
 * for IOC 576, 675 Hz for IOC 288), finds the line starts on the phasing
 * lines (and from them the slant from a sample-clock error), hands over
 * lines of grey bytes (0 black, 255 white) and ends at the 450 Hz stop tone.
 * Lines are pi x IOC pixels (1810 for IOC 576, 905 for IOC 288) unless
 * sbx_wefax_rx_set_width() asks for another width; a line covers the whole
 * line period, so its first 5 % is the white margin the station sends.
 * Lines reach the callback about 1.1 s after they were received.
 *
 * The line rate is not in the signal: set it with sbx_wefax_rx_set_lpm()
 * (120 at start; station schedules list it as RPM/IOC, e.g. 120/576).
 *
 * Built from the published figures (Australian Bureau of Meteorology, NOAA
 * radiofax schedules); tested only on our own encoder's audio, not on a
 * real station or recording. Integers and pointers only. One task;
 * callbacks must not call back in.
 */
/* SDK: private */
/* Receive only on the air so far; the encoder makes audio (for tests and an
 * SSB audio transmit path) or the transmitter's frequency
 * (sbx_wefax_tx_read_freq, for the digital FREQ path: radiofax is FM, one
 * tone at a time); the pure sbx_wefax_tx_seconds works with no area lent. */
/* SDK: public */
#ifndef SHACKBOX_WEFAX_H
#define SHACKBOX_WEFAX_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The WEFAX state (about 62 kB: the decoder and encoder) lives in memory
 * the caller lends, not a static: sbx_wefax_work_init(mem,
 * sbx_wefax_work_size()) before using the calls below, sbx_wefax_work_done()
 * before freeing it. With no area lent every call does nothing (returns 0 or
 * nothing); the pure sbx_wefax_width works either way. */
uint32_t sbx_wefax_work_size(void);             /* bytes; any alignment */
int  sbx_wefax_work_init(void *mem, uint32_t len); /* 0; -1 NULL, -2 small, -3 already lent */
void sbx_wefax_work_done(void);                 /* every call does nothing until the next init */

/* start(ioc): a start tone, a chart begins (ioc 576 or 288).
 * line(y, grey, width): line y (from 0) is in, width bytes, valid during
 * the call only; lines come in order. end(lost): 0 = stop tone, 1 = the
 * signal went for 3 s, or no phasing was found. Any may be NULL. */
void sbx_wefax_rx_set(void (*start)(int ioc),
                      void (*line)(int y, const uint8_t *grey, int width),
                      void (*end)(int lost));
void sbx_wefax_rx_reset(void);
int  sbx_wefax_rx_busy(void);
void sbx_wefax_rx_push(const int16_t *x, uint32_t n);

/* Settings; they take effect at the next start tone. Each int-returning
 * one gives 1 if the value was taken. */
int  sbx_wefax_rx_set_lpm(int lpm);          /* 60..240, 120 at start */
void sbx_wefax_rx_set_width(uint32_t width); /* 0 = pi x IOC, max 1810 */
int  sbx_wefax_rx_set_clock_ppm(int32_t ppm);/* known clock error, +-3000 */
void sbx_wefax_rx_auto_slant(int on);        /* 1 at start: measure slant */
int  sbx_wefax_rx_set_shift(int hz);         /* 800 at start; 850 for +-425 Hz */

/* Measured on the chart in progress (or the last one). */
int32_t sbx_wefax_rx_tuning_hz(void);        /* carrier minus 1900 Hz */
int32_t sbx_wefax_rx_slant_ppm(void);        /* clock error the lines use */

/* Pixels a line for an IOC (pi x IOC; 0 outside 1..576). */
uint32_t sbx_wefax_width(int ioc);

/* SDK: private */
/* Transmit audio (start tone, 30 s phasing, lines, stop tone, 10 s black).
 * picture(y, grey) must fill grey[0 .. sbx_wefax_width(ioc)) with line y.
 * ioc 576 or 288, lpm 60..240, rate 8000..48000. Returns 1 if started. */
int      sbx_wefax_tx_start(int ioc, int lpm, uint32_t lines, uint32_t rate,
                            void (*picture)(int y, uint8_t *grey));
/* Up to n samples; 0 when finished. */
uint32_t sbx_wefax_tx_read(int16_t *out, uint32_t n);
/* Seconds the whole transmission takes, rounded up; 0 if refused. */
uint32_t sbx_wefax_tx_seconds(int ioc, int lpm, uint32_t lines);

/* As tx_read, but the transmitter's frequency for the digital FREQ path:
 * Q15 of 4000 Hz, each sample the tone the audio would have (1500 Hz black
 * to 2300 Hz white above the dial in USB; the start and stop signals as
 * black-white alternation). Start the chart at rate 24000 for that path;
 * use this or tx_read for a chart, not both. Up to n samples; 0 when
 * finished. Key-down is the whole transmission (sbx_wefax_tx_seconds).
 * NOT bench tested. */
uint32_t sbx_wefax_tx_read_freq(int16_t *out, uint32_t n);
/* SDK: public */

#ifdef __cplusplus
}
#endif

#endif

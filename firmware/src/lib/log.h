/* The log (log.c): one place every program writes to, from power-on on.
 *
 * Every line has the same form:
 *
 *       12.345 I dsp    SHARC running, SD, 153084 bytes, 704 ms
 *
 * seconds since the log began (power-on), a level letter (E error,
 * W warning, I information, D debugging), the part of the program, the
 * text. In a .c file:
 *
 *     #define LOG_TAG "dsp"               before including log.h
 *     LOGI("SHARC running, %s", from);    no newline: the log adds it
 *
 * The lines are kept in a ring in RAM at RAM_LOG that BOOT.BIN and
 * APP.BIN both use and neither clears, so APP.BIN's log goes on from
 * BOOT.BIN's, and after a crash BOOT.BIN still has what APP.BIN wrote.
 * A cold start of BOOT.BIN begins a new log, unless the ring in RAM is
 * still sound (a run that ended without the power going): then it goes
 * on after a "power-on" line, so that what led to the restart reaches the
 * card. The console prints it ("log"), and as it is written ("log on");
 * log_card.c writes it to the SD card.
 *
 * Secrets (the Wi-Fi and console passwords, the network's name) given to
 * log_secret() never go in: each occurrence in a line becomes stars.
 *
 * Safe from any task and from interrupts; no FreeRTOS. */
#ifndef LOG_H
#define LOG_H

#include <stdint.h>

enum log_level { LOG_ERROR, LOG_WARN, LOG_INFO, LOG_DEBUG };

/* First in main(), before anything that may log. @fresh: BOOT.BIN after
 * power-on: the times begin again, and a new log unless the one in RAM is
 * sound (log_ring_sound); else go on with the one in RAM, if it is sound. */
void log_init(int fresh);
/* The ring in RAM holds a log: its header checks, and its lines are text
 * (not what a power cut or another program left there) */
int log_ring_sound(void);

#define LOG_LINE_MAX 448                /* a line's bytes at most, with its end */

void log_write(enum log_level level, const char *tag, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

#ifndef LOG_TAG
#define LOG_TAG "-"
#endif
#define LOGE(...) log_write(LOG_ERROR, LOG_TAG, __VA_ARGS__)
#define LOGW(...) log_write(LOG_WARN, LOG_TAG, __VA_ARGS__)
#define LOGI(...) log_write(LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGD(...) log_write(LOG_DEBUG, LOG_TAG, __VA_ARGS__)

/* The next whole line from position *@from on (advanced past it), NUL-
 * ended in @out (@max bytes; a longer line is cut); its length, 0 when
 * there is no more. A position that was overwritten moves on to the
 * oldest line kept. */
int log_read_line(uint32_t *from, char *out, int max);
uint32_t log_head(void);                /* the position after the last byte */
uint32_t log_oldest(void);              /* the first line still kept */
/* the level of a line log_read_line() gave */
enum log_level log_line_level(const char *line);

/* How far the lines have reached the card (log_card.c): a position as
 * log_head()'s; moved on only, never past the head */
uint32_t log_saved(void);
void log_set_saved(uint32_t at);
/* 1 if an E or W line came after log_saved() */
int log_urgent(void);

/* @text (NUL-ended; 0 or "" forgets) is a secret: from now on every
 * occurrence of it in a line is written as stars. LOG_SECRET_MIN bytes
 * at least, else ignored (a shorter one would mask ordinary words; never
 * written by our own lines anyway). */
#define LOG_SECRETS    10               /* the Wi-Fi password, the console's, the network's name, Winlink's two, the hotspot's three, the call look-up's two */
#define LOG_SECRET_SSID 2               /* the Wi-Fi network's name (wifi.c) */
#define LOG_SECRET_WLKEY 3              /* the operator's own Winlink API key (wl_cfg.c, WINLINK.TXT) */
#define LOG_SECRET_WLPASS 4             /* the operator's Winlink password, typed on the radio, in RAM only (wl_run.c) */
#define LOG_SECRET_HOTSPOT 5            /* the DMR networks' passwords, 5..7: one a hotspot link (app/hs_net.c) */
#define LOG_SECRET_LOOKUP 8             /* QRZ's and HamQTH's passwords, 8 and 9 (app/lookup_net.c, LOOKUP.TXT) */
#define LOG_SECRET_MAX 64
#define LOG_SECRET_MIN 4
void log_secret(int slot, const char *text);

/* A network's name for a log line without spelling it: its first
 * character and its length ("M... (12 characters)"), "(none)" for none;
 * into @out (@size bytes, cut to fit), which it returns. wifi.c logs SSIDs
 * only this way (tools/test_log_secrets.py checks). */
#define LOG_MASKED_MAX 32
const char *log_mask_name(char *out, int size, const char *name);

/* The clock's count wraps every 12 minutes; something must look at it
 * more often than that to keep the time right (the remote poll does). */
void log_tick(void);
/* That count with its wraps, TICKS_PER_MS a millisecond: it goes on from
 * program to program (BOOT.BIN and a card app included) until the power
 * goes. @run: which power-on's it is, another after each */
uint64_t log_clock(uint32_t *run);

#endif

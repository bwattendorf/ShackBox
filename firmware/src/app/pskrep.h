/* PSKReporter spots (pskrep.c, pskrep_run.c; docs/PSKREPORTER.md): what
 * this radio's own decoders hear (FT8, FT4, JT65, WSPR) reported to
 * PSKReporter (https://pskreporter.info) as a receiving station, over the
 * radio's Wi-Fi. Bruce (W1BAW, 2026-12-20): ShackBox SENDS spots.
 *
 * shackbox-modes' crates/pskreport (include/shackbox_pskreport.h,
 * sbx_psk_rep_*) builds the datagrams and keeps PSKReporter's rules: at
 * most one datagram every five minutes, timed from when it was turned on
 * with random delays (never on the clock), a call at most once per five
 * minutes and once an hour on the same band, at most 128 spots waiting,
 * nothing while the time is unknown, the record formats in the first
 * three datagrams and then hourly. This file is its glue, no RTOS and no
 * radio (host tested, tests/test_pskrep.c); pskrep_run.c feeds it from
 * the decoders and hands its datagrams to the Wi-Fi task (wifi/udp_psk.h).
 *
 * What is sent, and nothing else: our call (SET > My call, the FT8 call),
 * our locator CUT TO 4 CHARACTERS (a 6-character grid from the GPS or the
 * settings is never sent: Bruce's full grid is private), the software
 * name PSKREP_SOFTWARE ("ShackBox" and the version: nothing personal), and
 * for each station heard its call, its 4-character locator when its
 * message had one, the frequency, the mode and the slot's start. No SNR
 * (the library's default: PSKReporter's standard records carry SNR only
 * with IMD), no antenna text, no GPS position.
 *
 * Nothing is queued or sent unless SET > Function > PSKReporter is ON
 * (OFF by default, Bruce 2026-12-22: until it is set up), our call and a locator are set; nothing is sent
 * unless the Wi-Fi is joined. Nothing here transmits on the air: Wi-Fi
 * only, not through tx_guard.
 *
 * One task: the library's state is one task's (pskrep_run.c: main.c's
 * dsp task, which has the VFP the library is built for), in memory lent
 * from the heap only while reporting is active. */
#ifndef PSKREP_H
#define PSKREP_H

#include <stdint.h>
#include "ft8_slot.h"
#include "wspr_slot.h"

/* PSKREPORTER IN THE FIRMWARE: 1 since int19; 0 leaves it out (pskrep_poll
 * and udp_psk_poll do nothing, the library is not linked, the console's
 * "pskrep" says why and SET > Function > PSKReporter is greyed; the
 * setting byte (861) stays). The library's state (PSKREP_QUEUE waiting
 * spots, the calls heard in the last hour: pskrep_work_bytes(), about
 * 10.9 KB) is not its static: it is lent from the heap only while
 * reporting is active and given back when it stops, so only the code
 * counts below the MMU table, about 17 KB: build.py found 58,592 bytes
 * free there with 0 and 41,672 with 1 (2026-12-21, once the RX HISTORY's
 * file buffer went to the heap; in int18 1 left 18,888, under the 32,768
 * floor). The glue (pskrep.c) is host tested either way. */
#ifndef PSKREP_BUILD
#define PSKREP_BUILD 1
#endif

#ifndef SHACKBOX_VERSION
#define SHACKBOX_VERSION "beta"         /* a release build may give its own */
#endif
#define PSKREP_SOFTWARE "ShackBox " SHACKBOX_VERSION

/* settings.pskrep (byte 861): PSKREP_SAVED_ON ON; anything else OFF: 0
 * (the default, a reset, and every file from before it, including those
 * that held 0 when 0 meant ON), 1 (the old OFF), a damaged byte. OFF by
 * default (Bruce, 2026-12-22: off until it is set up) */
#define PSKREP_SAVED_ON 2
int pskrep_on_of(int saved);

/* the locator sent for us: the first 4 characters of @grid (a 4- to
 * 8-character Maidenhead locator, either case), upper case, into @out (5
 * bytes): 0, or -1 (none: not a locator) and @out "" */
int pskrep_grid4(const char *grid, char out[5]);

/* the Unix time of the slot that started @slot_s UTC seconds into the day
 * (an FT8 or WSPR decode's), the time now @unix_now: today's, or
 * yesterday's for a slot after now (the decode came after midnight); 0
 * when the time is not known */
uint32_t pskrep_slot_unix(uint32_t unix_now, uint32_t slot_s);

/* what the station and the network are, each second */
struct pskrep_in {
    int on;                             /* pskrep_on_of(settings.pskrep) */
    const char *call;                   /* our call, "" or 0 none */
    const char *grid;                   /* our locator (any length: cut to 4 here), "" or 0 none */
    int wifi;                           /* the Wi-Fi joined, the sender ready for a datagram */
    uint32_t mono_s;                    /* seconds from a steady clock */
    uint32_t unix_s;                    /* the real time (GPS), 0 not known */
};

/* the library's queue and duplicate memory: shackbox-modes' own sizes */
#define PSKREP_QUEUE 128                /* spots waiting (SBX_PSK_REP_QUEUE_MAX) */
#define PSKREP_SEEN  256                /* calls remembered for the duplicate rules */

/* the state: one, the task's own */
struct pskrep {
    int active;                         /* the library on with our station */
    char call[13], grid[5];             /* the station given to the library */
    uint32_t datagrams;                 /* handed to the sender */
    uint32_t seed;                      /* the next start's (random) */
    uint32_t no_room;                   /* starts refused: no memory lent */
    void *work;                         /* the library's state: lent while active, else 0 */
    void *(*take)(uint32_t n);          /* lends @n bytes (any alignment), 0 none */
    void (*give)(void *m);              /* gives back what take lent */
};

/* the bytes lent while active (sbx_psk_rep_work_size) */
uint32_t pskrep_work_bytes(void);

/* once: nothing active, nothing lent; @seed random (the session's
 * identifier and the send times come from it); @take and @give lend the
 * library's state while reporting is active (pskrep_step) */
void pskrep_init(struct pskrep *p, uint32_t seed, void *(*take)(uint32_t n), void (*give)(void *m));

/* every second: the library turned on or off as @in says (on: its state
 * lent by p->take, nothing if refused, asked again the next second; off:
 * what was waiting dropped and the memory given back), and a datagram due written into @out (@cap bytes,
 * SBX_PSK_REP_MAX_DATAGRAM is enough): its length, or 0 nothing to send
 * (off, no call, no locator, no Wi-Fi, not due) */
int pskrep_step(struct pskrep *p, const struct pskrep_in *in, uint8_t *out, int cap);

/* the record formats sent again (the sender's socket was opened anew) */
void pskrep_new_socket(struct pskrep *p);

/* a decode heard: queued for the next datagram. 0 queued; 1 not one to
 * report (inactive, our own call, no sender call, a hashed call, the
 * frequency not known, the time not known); < 0 the library's refusal
 * (shackbox_pskreport.h: -7 already reported) */
int pskrep_ft8(struct pskrep *p, const struct ft8_line *l, uint32_t mono_s, uint32_t unix_now);
int pskrep_wspr(struct pskrep *p, const struct wspr_spot *s, uint32_t mono_s, uint32_t unix_now);

/* the firmware (pskrep_run.c): main.c's dsp task, every pass (it keeps
 * to once a second itself); @s the settings it already holds */
struct settings;
void pskrep_poll(uint32_t now_ms, const struct settings *s);
/* for the console's "pskrep": a line of what it is doing */
void pskrep_info(void);

#endif

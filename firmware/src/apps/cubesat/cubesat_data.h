/* CUBESAT.BIN's data, with no screen or radio calls (tests/test_cubesat.c):
 *
 *  - the satellite list from the card's SAT folder (\IC-705\SAT\SATS.TXT,
 *    the same file the SAT app reads: "NORAD  downlink-MHz  mode  name"),
 *    each entry a downlink and a voice mode, and the USB dial that puts a
 *    downlink's carrier at a chosen audio centre so the BPSK receiver
 *    (crates/bpsk1200) hears it;
 *  - a ring of the last frames decoded as TNC2 text, for the screen;
 *  - a card record line and the rotation-due check for the frame log;
 *  - the app's own settings file CUBESAT.TXT (centre, scramble, loop
 *    bandwidth, save), read and written as plain "key=value" lines.
 *
 * Receive only: nothing here keys the radio, and there is no transmit
 * code. The 1200 bit/s BPSK decoding itself is the library's
 * (include/shackbox_bpsk1200.h); this file is the app's bookkeeping. */
#ifndef CUBESAT_DATA_H
#define CUBESAT_DATA_H

#include <stdint.h>

/* ------------------------------------------------------------- settings */

/* the carrier's audio centre: at least 1500 Hz keeps the signal's lower
 * sidebands off 0 Hz (include/shackbox_bpsk1200.h); below ~1200 Hz the
 * frequency loop sits off and decodes nothing */
#define CUBE_CENTRE_LO   1200
#define CUBE_CENTRE_HI   2600
#define CUBE_CENTRE_DEF  1500
#define CUBE_LOOP_LO     10
#define CUBE_LOOP_HI     200
#define CUBE_LOOP_DEF    40

struct cube_cfg {
    int centre_hz;                      /* CUBE_CENTRE_LO..HI */
    int scrambled;                      /* 1 G3RUH (most satellites), 0 plain NRZI */
    int loop_bw;                        /* CUBE_LOOP_LO..HI Hz */
    int save;                           /* 1: keep frames to the card */
};

void cube_cfg_defaults(struct cube_cfg *c);
/* read "key=value" lines of @bytes (@len), each clamped into range; the
 * fields not named keep their value in @c. Returns the lines understood. */
int cube_cfg_parse(const char *bytes, int len, struct cube_cfg *c);
/* write @c as the file into @out (@cap); the length (0 if @cap too small) */
int cube_cfg_format(char *out, int cap, const struct cube_cfg *c);

/* ------------------------------------------------------- the satellites */

#define CUBE_SAT_MAX  24
#define CUBE_NAME     16                 /* with the NUL */

enum { CUBE_MODE_NONE, CUBE_MODE_FM, CUBE_MODE_USB, CUBE_MODE_LSB, CUBE_MODE_CW, CUBE_MODE_AM };

struct cube_sat {
    char name[CUBE_NAME];               /* "" none: the NORAD number is shown */
    uint32_t down_hz;                   /* the downlink, Hz; never 0 for a kept entry */
    uint32_t catalog;                   /* the NORAD number */
    uint8_t mode;                       /* CUBE_MODE_* (the voice mode; BPSK is heard in USB) */
};

struct cube_sat_list {
    int n;                              /* 0..CUBE_SAT_MAX */
    struct cube_sat e[CUBE_SAT_MAX];
    int lines;                          /* entry lines read */
    int bad;                            /* lines not understood */
    int more;                           /* more than CUBE_SAT_MAX wanted */
};

/* one SATS.TXT line of @n characters: 1 an entry (into @cat, @down_hz,
 * @mode, @name of up to CUBE_NAME - 1), 0 a blank line or a comment, -1
 * not understood. The same format as the SAT app's sat_list_line. */
int cube_sat_line(const char *l, int n, uint32_t *cat, uint32_t *down_hz, int *mode, char *name);
/* @bytes (@len) of the SATS.TXT file into @out (its fields filled) */
void cube_sats_parse(const char *bytes, int len, struct cube_sat_list *out);
/* the voice mode's word ("FM"), "" for none */
const char *cube_mode_name(int mode);

/* The USB dial that puts @down_hz at @centre_hz of audio (in USB the audio
 * frequency is RF minus the dial). @centre_hz is clamped into the centre
 * range. 0 if @down_hz is too low to place there (never for a real
 * satellite). Receive only: this tunes the dial, it never keys. */
uint32_t cube_tune_dial(uint32_t down_hz, int centre_hz);

/* ------------------------------------------------------------- frames */

#define CUBE_FR_MAX   32                /* frames kept for the screen */
#define CUBE_TNC2_MAX 160               /* a TNC2 line kept, with the NUL */

struct cube_frame {
    char text[CUBE_TNC2_MAX];           /* "SRC>DST,PATH:info"; "" an empty slot */
    uint32_t seq;                       /* 1.. : the order heard */
    int32_t offset_dhz;                 /* the carrier offset when heard, tenths of a Hz */
    char sat[CUBE_NAME];                /* the satellite tuned from the list, "" none */
};

struct cube_frames {
    struct cube_frame f[CUBE_FR_MAX];   /* a ring, newest last */
    int n;                              /* 0..CUBE_FR_MAX kept */
    int head;                           /* where the next one goes */
    uint32_t total;                     /* all added, for the sequence number */
};

void cube_frames_clear(struct cube_frames *s);
/* add a frame (TNC2 text, the carrier offset, the satellite name or "") */
void cube_frames_add(struct cube_frames *s, const char *tnc2, int32_t offset_dhz, const char *sat);
/* frame @i: 0 the newest .. s->n - 1 the oldest; 0 if there is no such */
const struct cube_frame *cube_frames_at(const struct cube_frames *s, int i);

/* ------------------------------------------------------------- the card */

#define CUBE_FILE_MAX (256u * 1024u)    /* a frame-log file's cap before it rotates */

/* a frame's record line "seq sat offset tnc2\n" into @out (@cap); its
 * length, 0 if @cap is too small */
int cube_record(char *out, int cap, const struct cube_frame *f);
/* 1 if a file of @size would pass CUBE_FILE_MAX after @add more bytes */
int cube_rotate_due(uint32_t size, uint32_t add);

#endif

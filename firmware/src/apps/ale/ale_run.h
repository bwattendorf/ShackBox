/* ALE.BIN's work (ale_run.c; docs/APPS.md, MANUAL "ALE"): 2G ALE receive
 * with shackbox-modes' receiver (shackbox_ale.h: MIL-STD-188-141 Appendix
 * A / FED-STD-1045A 8-FSK; its ~1.7 KB of state in memory the app lends),
 * and a heard-stations list made from it for the screen.
 *
 * The radio in USB on an ALE calling channel; the audio is the kit's
 * 12 kHz feed. Receive only: nothing here keys, tunes or asks for a
 * transmission; the heard list is shown, the operator tunes.
 *
 * Pure: the app's task calls it (ale_app.c), the host test too
 * (tests/test_ale_app.c, on the library's PC build). */
#ifndef ALE_RUN_H
#define ALE_RUN_H

#include <stdint.h>

#define ALE_HEARD   10                  /* stations shown, freshest first */
#define ALE_CALL    16                  /* a call's bytes and its NUL */

/* the amateur ALE calling channels: HFLINK's HFN texting and sounding
 * channels for all regions (hflink.com/channels, list of 15 July 2019),
 * USB, the dial */
#define ALE_CHANS   8
extern const uint32_t ale_chan_hz[ALE_CHANS];
/* SCAN's next channel after @at; bit i of @skip: channel i left out. @at
 * itself when every other one is */
int ale_chan_next(int at, uint32_t skip);

struct ale_heard_line {
    char call[ALE_CALL];
    uint8_t kind;                       /* SBX_ALE_* word type (TO, TIS ...) */
    uint8_t sounding;                   /* 1: identified with no call to anyone */
    uint8_t quality;                    /* 0..31, higher is a cleaner copy */
    uint16_t count;                     /* times heard */
    uint32_t last_seconds;              /* seconds since the start when last heard */
    uint32_t hz;                        /* the dial when it was; 0 not known */
};

/* what the screen shows: a copy, the app's task makes it (ale_run_view) */
struct ale_view {
    int n_heard;
    struct ale_heard_line heard[ALE_HEARD];     /* freshest last_seconds first */
    uint32_t words, soundings, sections;        /* decoded, soundings, call groups */
    uint32_t seconds;                   /* audio processed */
    int last_kind;                      /* the last word's type, or -1 */
    char last_chars[4];                 /* its three characters and a NUL */
};

/* the receiver in @work (@len bytes, at least sbx_ale_work_size()) at
 * 12 kHz. 0, or -1 (too small, or the library refused) */
int ale_run_start(void *work, uint32_t len);
/* the receiver let go */
void ale_run_stop(void);
/* forget everything heard, keep listening */
void ale_run_reset(void);
/* @n samples of 12 kHz audio */
void ale_run_audio(const int16_t *x, int n);
/* the dial is at @hz from now (any task) */
void ale_run_dial(uint32_t hz);
/* what the screen shows, now: call it several times a second, it notes
 * the dial for each station newly heard */
void ale_run_view(struct ale_view *v);
/* a word type's short name (TO, TIS, TWAS, FROM, DATA, THRU, CMD, REP, or
 * "?" for an unknown kind) */
const char *ale_run_type(int kind);

#endif

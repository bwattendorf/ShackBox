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

struct ale_heard_line {
    char call[ALE_CALL];
    uint8_t kind;                       /* SBX_ALE_* word type (TO, TIS ...) */
    uint8_t sounding;                   /* 1: identified with no call to anyone */
    uint8_t quality;                    /* 0..31, higher is a cleaner copy */
    uint16_t count;                     /* times heard */
    uint32_t last_seconds;              /* seconds since the start when last heard */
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
/* what the screen shows, now */
void ale_run_view(struct ale_view *v);
/* a word type's short name (TO, TIS, TWAS, FROM, DATA, THRU, CMD, REP, or
 * "?" for an unknown kind) */
const char *ale_run_type(int kind);

#endif

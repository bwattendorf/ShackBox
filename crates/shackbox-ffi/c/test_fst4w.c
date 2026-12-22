/* Host check of the FST4W C interface (shackbox_fst4w.h): make a message's
 * tone numbers, build clean 4-FSK audio from them the way a bench would,
 * push it through the receiver and read the spot back.
 *   make -C crates/shackbox-ffi/c test_fst4w */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shackbox_fst4w.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

#define PI   3.14159265358979323846
#define RATE 12000
#define SPB  8192              /* samples per symbol, FST4W-120 at 12 kHz */
#define TONE_HZ 1.46484375     /* 12000/8192 */
#define SLOT (120 * RATE)

/* Build one slot of clean, phase-continuous 4-FSK audio: the 160 tones at
 * base + tone*TONE_HZ, starting 1 s in, peak `amp`. */
static void build(int16_t *audio, const uint8_t *tones, double base, int amp)
{
    memset(audio, 0, (size_t)SLOT * sizeof(int16_t));
    double phase = 0.0;
    long n = RATE; /* start 1 s into the slot */
    for (int k = 0; k < SBX_FST4W_SYMBOLS; k++) {
        double f = base + tones[k] * TONE_HZ;
        for (int s = 0; s < SPB; s++, n++) {
            if (n < SLOT)
                audio[n] = (int16_t)(amp * sin(phase));
            phase += 2.0 * PI * f / RATE;
            if (phase > PI)
                phase -= 2.0 * PI;
        }
    }
}

int main(void)
{
    /* Tones of a message. */
    uint8_t tones[SBX_FST4W_SYMBOLS];
    CHECK(sbx_fst4w_tones("W1BAW", "FN42", 37, tones) == 0);
    int in_range = 1;
    for (int i = 0; i < SBX_FST4W_SYMBOLS; i++)
        if (tones[i] > 3)
            in_range = 0;
    CHECK(in_range);

    /* Bad fields are refused. */
    CHECK(sbx_fst4w_tones("W1BAW", "FN42", 22, tones) == -1);   /* bad power */
    CHECK(sbx_fst4w_tones(NULL, "FN42", 37, tones) == -1);
    CHECK(sbx_fst4w_tones("W1BAW", "ZZ99", 37, tones) == -1);   /* bad grid */

    /* Remake the good tones and decode a clean slot. */
    CHECK(sbx_fst4w_tones("W1BAW", "FN42", 37, tones) == 0);
    int16_t *audio = malloc((size_t)SLOT * sizeof(int16_t));
    if (!audio) {
        printf("test_fst4w: no memory\n");
        return 1;
    }
    build(audio, tones, 1500.0, 2000);

    CHECK(sbx_fst4w_start() == 0);
    for (long off = 0; off < SLOT; off += 4096) {
        long n = SLOT - off < 4096 ? SLOT - off : 4096;
        sbx_fst4w_push(audio + off, (uint32_t)n);
    }
    CHECK(sbx_fst4w_seconds() >= 110);
    int n = sbx_fst4w_finish();
    CHECK(n == 1);
    struct sbx_fst4w_spot sp;
    CHECK(sbx_fst4w_spot(0, &sp) == 0);
    CHECK(strcmp(sp.call, "W1BAW") == 0);
    CHECK(strcmp(sp.grid, "FN42") == 0);
    CHECK(sp.dbm == 37);
    CHECK(abs(sp.freq_dhz - 15000) <= 10);   /* 1500.0 Hz */
    CHECK(sp.dt_ds >= -3 && sp.dt_ds <= 3);  /* ~1 s in */
    CHECK(sbx_fst4w_spot(1, &sp) == -1);
    CHECK(sbx_fst4w_spot(-1, &sp) == -1);

    /* A slot of silence decodes nothing. */
    memset(audio, 0, (size_t)SLOT * sizeof(int16_t));
    sbx_fst4w_start();
    for (long off = 0; off < SLOT; off += 4096) {
        long m = SLOT - off < 4096 ? SLOT - off : 4096;
        sbx_fst4w_push(audio + off, (uint32_t)m);
    }
    CHECK(sbx_fst4w_finish() == 0);

    free(audio);
    if (failures) {
        printf("test_fst4w: %d checks failed\n", failures);
        return 1;
    }
    printf("test_fst4w: all checks passed\n");
    return 0;
}

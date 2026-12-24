/* Host check of the JS8 C interface: the frames and tones of a message
 * (against JS8Core's, through tools/js8ref), audio made here from the
 * tones plus noise, then a receiver in memory from the heap: start, push,
 * finish, the decodes and the joined message; the struct layout; refusals.
 *   make -C crates/shackbox-ffi/c test_js8 && ./test_js8 */
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shackbox_js8.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define RATE 12000
static int16_t audio[RATE * 15];

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static unsigned seed = 4242;
static double gauss(void)
{
    double u = 0.0;
    for (int j = 0; j < 12; j++) {
        seed = seed * 1103515245u + 12345u;
        u += ((seed >> 8) & 0xFFFF) / 65536.0;
    }
    return u - 6.0;
}

/* Add a frame's tones at base_hz, starting 0.5 s into the slot. */
static void add(const uint8_t *tones, double base_hz, double amp)
{
    int sym = 1920, at = RATE / 2;
    double ph = 0.0;
    for (int n = 0; n < 79 * sym; n++) {
        audio[at + n] += (int16_t)(amp * sin(ph));
        ph += 2.0 * M_PI * (base_hz + tones[n / sym] * 6.25) / RATE;
    }
}

int main(void)
{
    CHECK(sizeof(struct sbx_js8_decode) == 124);
    CHECK(offsetof(struct sbx_js8_decode, text) == 16);
    CHECK(offsetof(struct sbx_js8_decode, freq_dhz) == 116);
    CHECK(offsetof(struct sbx_js8_decode, dt_cs) == 122);

    CHECK(sbx_js8_slot_seconds(SBX_JS8_NORMAL) == 15);
    CHECK(sbx_js8_start_ms(SBX_JS8_FAST) == 200);
    CHECK(sbx_js8_symbol_samples(SBX_JS8_SLOW) == 3840);
    CHECK(sbx_js8_slot_seconds(9) == -1);

    /* A directed SNR report, one frame: JS8Core makes "VocUvMCmZHaN" type 3. */
    char frames[13 * 8];
    uint8_t types[8];
    int n = sbx_js8_frames("W1BAW", "HM50", "QA1BC", "QA1BC SNR -08", SBX_JS8_NORMAL, 0,
                           NULL, NULL, frames, types, 8);
    CHECK(n == 1);
    CHECK(strcmp(frames, "VocUvMCmZHaN") == 0);
    CHECK(types[0] == 3);
    /* A heartbeat then the SNR report: two messages. */
    uint8_t t1[SBX_JS8_SYMBOLS], t2[SBX_JS8_SYMBOLS];
    CHECK(sbx_js8_tones(SBX_JS8_NORMAL, "VocUvMCmZHaN", 3, t1) == 0);
    CHECK(sbx_js8_tones(SBX_JS8_NORMAL, "3zM0t15kPap0", 3, t2) == 0);
    CHECK(t1[0] == 4 && t1[1] == 2 && t1[36] == 4);   /* Costas 4,2,5,6,1,3,0 */
    CHECK(sbx_js8_tones(SBX_JS8_NORMAL, "VocUvMCmZHa!", 3, t1) == -1);
    CHECK(sbx_js8_tones(SBX_JS8_NORMAL, "VocUvMCmZHaN", 3, t1) == 0);

    /* Fast text needs the dictionary: refused without one. */
    CHECK(sbx_js8_frames("W1BAW", "HM50", "", "HELLO WORLD", SBX_JS8_FAST, 0,
                         NULL, NULL, frames, types, 8) == -1);

    double sd = 800.0;
    double amp = sqrt(2.0 * sd * sd * 2500.0 / 6000.0 * pow(10.0, -1.2));  /* -12 dB */
    for (int i = 0; i < RATE * 15; i++) audio[i] = (int16_t)(sd * gauss());
    add(t1, 1200.0, amp);
    add(t2, 1800.0, amp);

    CHECK(sbx_js8_size(SBX_JS8_NORMAL, 3000, 100, 1) == 0);
    uint32_t size = sbx_js8_size(SBX_JS8_NORMAL, 100, 3100, 1);
    CHECK(size > 500000 && size < 1000000);
    printf("JS8 Normal 100..3100 Hz with the audio: %u bytes\n", size);
    void *mem = malloc(size);
    CHECK(sbx_js8_init(NULL, size, SBX_JS8_NORMAL, 100, 3100, 1) == -1);
    CHECK(sbx_js8_init(mem, size - 1, SBX_JS8_NORMAL, 100, 3100, 1) == -2);
    CHECK(sbx_js8_start(mem, 0) == -9);
    CHECK(sbx_js8_init(mem, size, 7, 100, 3100, 1) == -3);
    CHECK(sbx_js8_init(mem, size, SBX_JS8_NORMAL, 100, 3100, 1) == 0);
    CHECK(sbx_js8_set_dict(mem, NULL, NULL) == 0);
    CHECK(sbx_js8_start(mem, 1200) == 0);
    for (int i = 0; i < RATE * 15; i += 480) sbx_js8_push(mem, audio + i, 480);
    CHECK(sbx_js8_ms(mem) > 12000);
    int got = sbx_js8_finish(mem, 3);
    CHECK(got == 2);
    int seen = 0;
    for (int i = 0; i < got; i++) {
        struct sbx_js8_decode d;
        CHECK(sbx_js8_decode(mem, i, &d) == 0);
        printf("  %s type %d  %.1f Hz  %d dB  %+d cs  \"%s\"\n", d.frame, d.kind,
               d.freq_dhz / 10.0, d.snr_db, d.dt_cs, d.text);
        char msg[600];
        if (strcmp(d.frame, "VocUvMCmZHaN") == 0) {
            seen |= 1;
            CHECK(d.message == 2);
            CHECK(abs(d.freq_dhz - 12000) <= 32);
            CHECK(strcmp(d.text, "W1BAW: 3XA1BC SNR -08") == 0);
            CHECK(d.complete == 1);
            CHECK(sbx_js8_message(mem, i, msg, sizeof msg) > 0);
        }
        if (strcmp(d.frame, "3zM0t15kPap0") == 0) {
            seen |= 2;
            CHECK(d.message == 0);
            CHECK(strcmp(d.text, "W1BAW: @ALLCALL CQ CQ CQ HM50") == 0);
        }
        CHECK(d.snr_db > -16 && d.snr_db < -8);
        CHECK(abs(d.dt_cs) <= 5);
    }
    CHECK(seen == 3);
    struct sbx_js8_decode d;
    CHECK(sbx_js8_decode(mem, got, &d) == -1);
    sbx_js8_done(mem);
    CHECK(sbx_js8_finish(mem, 1) == -9);
    free(mem);

    if (fails) { printf("%d failed\n", fails); return 1; }
    printf("JS8 C interface: ok\n");
    return 0;
}

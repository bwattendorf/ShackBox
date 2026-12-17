/* Host check of the CW skimmer's C interface the way the ShackBox firmware
 * would call it: make two CW stations' audio here (Morse timing written
 * out below, not with the library), 150 Hz apart at different speeds, in
 * a little noise; push it in 10 ms pieces, take the spots and check the
 * calls, offsets and speeds; read the channels and their text. Struct
 * layouts are checked against what the Rust side expects.
 *   make -C crates/shackbox-ffi/c test_skim && ./test_skim */
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "shackbox_skim.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define FS 12000
#define SECS 40
static double mix[FS * SECS];

static const char *morse(char c)
{
    static const char *letters[26] = {
        ".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---",
        "-.-", ".-..", "--", "-.", "---", ".--.", "--.-", ".-.", "...", "-",
        "..-", "...-", ".--", "-..-", "-.--", "--.."};
    static const char *digits[10] = {
        "-----", ".----", "..---", "...--", "....-", ".....", "-....", "--...",
        "---..", "----."};
    if (c >= 'A' && c <= 'Z') return letters[c - 'A'];
    if (c >= '0' && c <= '9') return digits[c - '0'];
    return "";
}

/* Add `text` (repeated with a 2 s pause) at hz, wpm, peak amplitude amp,
 * starting at start s, with 5 ms raised-cosine edges. */
static void station(const char *text, double hz, double wpm, double amp, double start)
{
    int dit = (int)(1.2 / wpm * FS);
    int ramp = FS / 200;
    int t = (int)(start * FS);
    while (t < FS * SECS) {
        for (const char *p = text; *p && t < FS * SECS; p++) {
            if (*p == ' ') { t += 4 * dit; continue; } /* 7 with the 3 after each char */
            for (const char *e = morse(*p); *e; e++) {
                int len = (*e == '-') ? 3 * dit : dit;
                for (int i = 0; i < len && t + i < FS * SECS; i++) {
                    double env = 1.0;
                    if (i < ramp) env = 0.5 - 0.5 * cos(M_PI * i / ramp);
                    if (len - i < ramp) env = 0.5 - 0.5 * cos(M_PI * (len - i) / ramp);
                    mix[t + i] += amp * env * sin(2 * M_PI * hz * (t + i) / FS);
                }
                t += len + dit;
            }
            t += 2 * dit;
        }
        t += 2 * FS;
    }
}

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void)
{
    CHECK(sizeof(struct sbx_skim_spot) == 28);
    CHECK(offsetof(struct sbx_skim_spot, wpm_x10) == 12);
    CHECK(offsetof(struct sbx_skim_spot, call) == 16);
    CHECK(sizeof(struct sbx_skim_channel) == 12);
    CHECK(sbx_skim_start(8000) == -1);
    CHECK(sbx_skim_start(12000) == 0);
    CHECK(sbx_skim_max_channels() == 16);

    station("CQ CQ DE W1ABC W1ABC K", 800.0, 20.0, 3000.0, 0.3);
    station("CQ TEST DE K2XYZ K2XYZ K", 950.0, 28.0, 2000.0, 1.1);
    srand(5);
    static int16_t pcm[FS * SECS];
    for (int i = 0; i < FS * SECS; i++) {
        double u1 = (rand() + 1.0) / (RAND_MAX + 2.0), u2 = (rand() + 1.0) / (RAND_MAX + 2.0);
        double n = 200.0 * sqrt(-2 * log(u1)) * cos(2 * M_PI * u2);
        double v = mix[i] + n;
        pcm[i] = (int16_t)(v > 32767 ? 32767 : v < -32767 ? -32767 : v);
    }
    int got_w1 = 0, got_k2 = 0, other = 0;
    for (int i = 0; i < FS * SECS; i += 120) {
        sbx_skim_samples(pcm + i, 120);
        struct sbx_skim_spot s;
        while (sbx_skim_spot(&s) == 1) {
            printf("spot %-8s %7.1f Hz %4.1f WPM %5.1f dB at %u ms\n", s.call,
                   s.offset_dhz / 10.0, s.wpm_x10 / 10.0, s.snr_ddb / 10.0, s.t_ms);
            if (!strcmp(s.call, "W1ABC") && abs(s.offset_dhz - 8000) < 30 && abs(s.wpm_x10 - 200) < 30) got_w1++;
            else if (!strcmp(s.call, "K2XYZ") && abs(s.offset_dhz - 9500) < 30 && abs(s.wpm_x10 - 280) < 40) got_k2++;
            else other++;
        }
    }
    CHECK(got_w1 == 1);
    CHECK(got_k2 == 1);
    CHECK(other == 0);
    CHECK(sbx_skim_spots_lost() == 0);

    int active = 0;
    for (int i = 0; i < sbx_skim_max_channels(); i++) {
        struct sbx_skim_channel c;
        int r = sbx_skim_channel(i, &c);
        CHECK(r == 0 || r == 1);
        if (r == 1) {
            char text[64];
            int n = sbx_skim_channel_text(i, text, sizeof text);
            CHECK(n >= 0 && (size_t)n == strlen(text));
            printf("channel %d: %.1f Hz |%s|\n", i, c.offset_dhz / 10.0, text);
            if (strstr(text, "W1ABC") || strstr(text, "K2XYZ")) active++;
        }
    }
    CHECK(active == 2);
    char small[4];
    for (int i = 0; i < 16; i++) {
        int n = sbx_skim_channel_text(i, small, sizeof small);
        CHECK(n >= 0 && n <= 3 && small[n] == 0);
    }
    struct sbx_skim_channel c;
    CHECK(sbx_skim_channel(16, &c) == -1);
    CHECK(sbx_skim_spot(NULL) == -1);
    sbx_skim_stop();
    struct sbx_skim_spot s;
    CHECK(sbx_skim_spot(&s) == -1);

    if (fails) { printf("test_skim: %d FAILED\n", fails); return 1; }
    printf("test_skim: all passed\n");
    return 0;
}

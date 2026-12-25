/* Host check of the SELCAL C interface the way the ShackBox firmware
 * would call it: build a code's two tone pulses here (from the format,
 * not with the library), push them in pieces and take the code; set an
 * alert target and confirm it fires only for that code. The struct
 * layout is checked against what the Rust side expects.
 *   make -C crates/shackbox-ffi/c test_selcal && ./test_selcal */
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "shackbox_selcal.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define RATE 12000

/* The 16-set tone frequencies (Hz), designations A..S. */
static const struct {
    char ch;
    double hz;
} TONES16[16] = {
    {'A', 312.6}, {'B', 346.7}, {'C', 384.6}, {'D', 426.6},
    {'E', 473.2}, {'F', 524.8}, {'G', 582.1}, {'H', 645.7},
    {'J', 716.1}, {'K', 794.3}, {'L', 881.0}, {'M', 977.2},
    {'P', 1083.9}, {'Q', 1202.3}, {'R', 1333.5}, {'S', 1479.1},
};

static double freq_of(char ch)
{
    for (int i = 0; i < 16; i++)
        if (TONES16[i].ch == ch) return TONES16[i].hz;
    return 0.0;
}

static int16_t audio[RATE * 4];
static int alen;

static void add_silence(double secs)
{
    int n = (int)(secs * RATE);
    for (int k = 0; k < n; k++) audio[alen++] = 0;
}

static void add_pulse(double f1, double f2, double secs)
{
    int n = (int)(secs * RATE);
    int base = alen;
    for (int k = 0; k < n; k++) {
        double t = (base + k) / (double)RATE;
        double s = 6000.0 * (sin(2.0 * M_PI * f1 * t) + sin(2.0 * M_PI * f2 * t));
        audio[alen++] = (int16_t)s;
    }
}

static void build(const char *code)
{
    alen = 0;
    add_silence(0.3);
    add_pulse(freq_of(code[0]), freq_of(code[1]), 1.0);
    add_silence(0.2);
    add_pulse(freq_of(code[2]), freq_of(code[3]), 1.0);
    add_silence(0.3);
}

static void push_all(void)
{
    for (int i = 0; i < alen; i += 160) {
        int n = alen - i;
        if (n > 160) n = 160;
        sbx_selcal_push(&audio[i], n);
    }
}

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)

int main(void)
{
    /* Layout the Rust side asserts. */
    CHECK(sizeof(struct sbx_selcal_code) == 16);
    CHECK(offsetof(struct sbx_selcal_code, tones) == 5);
    CHECK(offsetof(struct sbx_selcal_code, is_target) == 9);
    CHECK(offsetof(struct sbx_selcal_code, seq) == 12);
    CHECK(sizeof(struct sbx_selcal_counts) == 16);

    CHECK(sbx_selcal_init(12, RATE) == -1); /* only 16 or 32 */
    CHECK(sbx_selcal_init(16, RATE) == 0);
    CHECK(sbx_selcal_set_target("JKPS") == 0);

    build("ABCD");
    push_all();
    build("JKPS");
    push_all();

    struct sbx_selcal_code c;
    CHECK(sbx_selcal_take(&c) == 1);
    CHECK(strcmp(c.code, "ABCD") == 0);
    CHECK(c.is_target == 0);
    CHECK(c.seq == 1);

    CHECK(sbx_selcal_take(&c) == 1);
    CHECK(strcmp(c.code, "JKPS") == 0);
    CHECK(c.is_target == 1); /* the target fires */
    CHECK(c.seq == 2);

    CHECK(sbx_selcal_take(&c) == 0); /* queue empty */

    struct sbx_selcal_counts n;
    sbx_selcal_counts(&n);
    CHECK(n.codes == 2 && n.targets == 1 && n.pulses == 4 && n.lost == 0);

    /* Null-safety. */
    sbx_selcal_push(NULL, 10);
    CHECK(sbx_selcal_take(NULL) == 0);
    sbx_selcal_counts(NULL);

    printf("PASS test_selcal\n");
    return 0;
}

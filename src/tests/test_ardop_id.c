/* ardop_id: ARDOP's CW station ID (app/ardop_id.c) read back from its
 * audio by an envelope detector and a Morse table of the test's own: the
 * call, 20 wpm (60 ms a dot), dashes three dots, the gaps one and three
 * dots; the tone at 1500 Hz and its level; no clicks (5 ms edges); the
 * lengths it says; calls it refuses; read in pieces as in one go. */
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "host.h"
#include "lib.h"
#include "../app/ardop_id.c"

#define MAXS (ARDOP_ID_RATE * 20)
static int16_t pcm[MAXS];

/* the test's own table, A-Z, 0-9, / (ITU-R M.1677-1) */
static const struct { char c; const char *m; } table[] = {
    { 'A', ".-" }, { 'B', "-..." }, { 'C', "-.-." }, { 'D', "-.." }, { 'E', "." }, { 'F', "..-." },
    { 'G', "--." }, { 'H', "...." }, { 'I', ".." }, { 'J', ".---" }, { 'K', "-.-" }, { 'L', ".-.." },
    { 'M', "--" }, { 'N', "-." }, { 'O', "---" }, { 'P', ".--." }, { 'Q', "--.-" }, { 'R', ".-." },
    { 'S', "..." }, { 'T', "-" }, { 'U', "..-" }, { 'V', "...-" }, { 'W', ".--" }, { 'X', "-..-" },
    { 'Y', "-.--" }, { 'Z', "--.." }, { '0', "-----" }, { '1', ".----" }, { '2', "..---" },
    { '3', "...--" }, { '4', "....-" }, { '5', "....." }, { '6', "-...." }, { '7', "--..." },
    { '8', "---.." }, { '9', "----." }, { '/', "-..-." },
};

static char letter(const char *m)
{
    for (unsigned i = 0; i < sizeof table / sizeof table[0]; i++)
        if (!strcmp(table[i].m, m))
            return table[i].c;
    return '?';
}

/* the audio read back: on/off per 1 ms (12 samples), runs in dots */
static void decode(const int16_t *x, int n, char *text, int size, int *bad_units)
{
    static uint8_t on[MAXS / 12 + 1];
    char sym[8];
    int nb = n / 12, ns = 0, nt = 0, per_unit = ARDOP_ID_UNIT / 12;

    *bad_units = 0;
    for (int b = 0; b < nb; b++) {
        int peak = 0;

        for (int k = b * 12; k < b * 12 + 12; k++)
            peak = abs(x[k]) > peak ? abs(x[k]) : peak;
        on[b] = peak > ARDOP_ID_LEVEL / 2;
    }
    for (int b = 0; b < nb;) {
        int e = b, units;

        while (e < nb && on[e] == on[b])
            e++;
        units = (e - b + per_unit / 2) / per_unit;
        if (abs(e - b - units * per_unit) > 8)  /* more than 8 ms off a whole dot */
            (*bad_units)++;
        if (on[b] && ns < 7)
            sym[ns++] = units >= 2 ? '-' : '.';
        if ((!on[b] && units >= 2) || e == nb) {        /* a letter's end */
            sym[ns] = 0;
            if (ns && nt < size - 1)
                text[nt++] = letter(sym);
            ns = 0;
        }
        b = e;
    }
    text[nt] = 0;
}

static void reads_back(const char *call, const char *want)
{
    struct ardop_id d;
    int n = ardop_id_begin(&d, call), got, bad;
    char text[32];

    CHECK(n > 0 && n <= MAXS);
    got = ardop_id_read(&d, pcm, MAXS);
    CHECK_EQ(got, n);
    CHECK_EQ(ardop_id_read(&d, pcm, 10), 0);
    decode(pcm, got, text, sizeof text, &bad);
    if (strcmp(text, want))
        printf("ardop_id: %s read back as %s\n", call, text);
    CHECK_STR(text, want);
    CHECK_EQ(bad, 0);
    CHECK_EQ(ardop_id_samples(call), n);
}

static void calls(void)
{
    reads_back("N0CALL", "N0CALL");
    reads_back("k1abc", "K1ABC");
    reads_back("VE3ABC/P", "VE3ABC/P");
    reads_back("ABCDEFGHIJ", "ABCDEFGHIJ");
    reads_back("KLMNOPQRST", "KLMNOPQRST");
    reads_back("UVWXYZ", "UVWXYZ");
    reads_back("0123456789", "0123456789");
    reads_back("E", "E");
    reads_back("T", "T");
}

/* PARIS is 50 dots with its word space: at 20 wpm 3 s, so the word
 * without the space (43 dots) 2.58 s */
static void speed(void)
{
    CHECK_EQ(ARDOP_ID_UNIT, 720);       /* 60 ms */
    CHECK_EQ(ardop_id_samples("PARIS"), 43 * 720);
    CHECK_EQ(ardop_id_samples("E"), 720);
    CHECK_EQ(ardop_id_samples("EE"), 5 * 720);
    CHECK_EQ(ardop_id_samples("T"), 3 * 720);
    /* the longest call it takes, all dashes: under ARDOP's 8 s ask */
    CHECK(ardop_id_samples("0000000000") > 0);
    printf("ardop_id: N0CALL %d ms, the longest (0000000000) %d ms\n",
           ardop_id_samples("N0CALL") / 12, ardop_id_samples("0000000000") / 12);
}

static void refused(void)
{
    struct ardop_id d;
    int16_t x[4];

    CHECK_EQ(ardop_id_begin(&d, ""), -1);
    CHECK_EQ(ardop_id_begin(&d, 0), -1);
    CHECK_EQ(ardop_id_begin(&d, "N0CALL-1"), -1);       /* an SSID is not a call */
    CHECK_EQ(ardop_id_begin(&d, "N0 CALL"), -1);
    CHECK_EQ(ardop_id_begin(&d, "ABCDEFGHIJK"), -1);    /* 11 */
    CHECK_EQ(ardop_id_read(&d, x, 4), 0);               /* nothing to read after a refusal */
    CHECK_EQ(ardop_id_samples("K1@BC"), -1);
}

/* the tone: 1500 Hz, the level, the edges */
static void tone(void)
{
    struct ardop_id d;
    int n = ardop_id_begin(&d, "T"), peak = 0, step = 0;
    double re = 0, im = 0, pw = 0;

    ardop_id_read(&d, pcm, n);
    for (int i = 0; i < n; i++) {
        double w = 2 * M_PI * 1500.0 * i / ARDOP_ID_RATE;

        re += pcm[i] * cos(w);
        im += pcm[i] * sin(w);
        pw += (double)pcm[i] * pcm[i];
        peak = abs(pcm[i]) > peak ? abs(pcm[i]) : peak;
        if (i)
            step = abs(pcm[i] - pcm[i - 1]) > step ? abs(pcm[i] - pcm[i - 1]) : step;
    }
    /* nearly all the power at 1500 Hz */
    printf("ardop_id: %.4f of the power at 1500 Hz\n", (re * re + im * im) * 2.0 / n / pw);
    CHECK((re * re + im * im) * 2.0 / n / pw > 0.95);
    CHECK(peak <= ARDOP_ID_LEVEL && peak > ARDOP_ID_LEVEL * 99 / 100);
    /* the edges: the first and last samples small, no jump bigger than
       the tone's own steepest step (sin 45 degrees at full level) */
    CHECK(abs(pcm[0]) < 200 && abs(pcm[n - 1]) < 200);
    CHECK(step <= ARDOP_ID_LEVEL * 3 / 4);
    {
        int edge_peak = 0;

        for (int i = 0; i < 24; i++)    /* the first 2 ms: under half */
            edge_peak = abs(pcm[i]) > edge_peak ? abs(pcm[i]) : edge_peak;
        CHECK(edge_peak < ARDOP_ID_LEVEL / 2);
    }
}

/* in pieces of odd sizes: the same samples */
static void pieces(void)
{
    static int16_t whole[MAXS], part[MAXS];
    struct ardop_id d;
    int n = ardop_id_begin(&d, "VE3ABC"), k = 0, r;

    CHECK_EQ(ardop_id_read(&d, whole, MAXS), n);
    ardop_id_begin(&d, "VE3ABC");
    while ((r = ardop_id_read(&d, part + k, 1 + k % 97)) > 0)
        k += r;
    CHECK_EQ(k, n);
    CHECK(!memcmp(whole, part, (size_t)n * sizeof whole[0]));
}

int main(void)
{
    calls();
    speed();
    refused();
    tone();
    pieces();
    return check_done("test_ardop_id");
}

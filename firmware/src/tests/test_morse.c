/* MENU > DIGITAL > MORSE (morse_play.c, morse_card.c, morse_run.c) on
 * shackbox-modes' Morse trainer, its PC build (as test_acars_rx), with
 * the radio's side stood in for: the radio task's 2 ms ticks and 10 ms
 * polls, the GUI task's polls, the DSP playing what it is sent in time,
 * and a FAT16 card image in RAM.
 *
 * - the Koch order: two characters in lesson 1, one more each lesson,
 *   always the lesson's new one, none twice, the last lesson all of them;
 * - the side tone's timing at 5..40 WPM, with and without Farnsworth: a
 *   dot 1200 / character speed ms, "PARIS " 60 / WPM s (50 dots);
 * - the echo trainer, keyed back on the touch key (straight key timing):
 *   right answers scored and the speed raised after the set run of them,
 *   a wrong one sent again and the speed not raised;
 * - the falling-letters game: each new letter played, keyed letters
 *   cleared and scored, the level rising and letters then falling faster;
 * - the settings: through TRAINER.SET on the card and back after the page
 *   is closed and opened; a damaged file, defaults; SCORES.TXT bounded;
 * - training files: a good one lent, a too-big one refused before it is
 *   read, a bad byte and a too-long line refused with their line;
 * - the audiobook (BOOK): a book bigger than a card read (several 512
 *   byte pieces) played sentence by sentence in order, chapters counted;
 *   PAUSE stops the sound at once and BOOK.MRK on the card says the
 *   sentence's offset; PLAY goes on from that sentence; BACK plays the
 *   one before; closed and opened, the book and its place are taken up
 *   from BOOK.MRK; the end said, and PLAY then starts it again;
 * - the trainer's memory (sbx_morse_work_*): the heap's from the page's
 *   open to its close and given back, opened and closed many times without
 *   a leak; the library refusing while the page is closed; a full heap:
 *   the page says so and nothing is practised, read or saved; the start-up
 *   greeting needs none of it;
 * - NEVER TRANSMITS: this file stands in for no transmit entry point
 *   (radio_tx_ask, tx_guard_*, radio_want_tx), so the trainer links
 *   without any; the transmit state stays off and the library's own
 *   transmit keyer idle after every poll; the paddle is kept from the
 *   DSP's keyer while practising (morse_play_paddle), so radio.c's BK-IN
 *   has nothing to start from (tools/test_tx_paths.py checks radio.c).
 *
 * Without the library's PC build the test says so and checks only what
 * does not depend on it (the paddle, the file size refusal, the names). */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "host.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/morse_play.c"
#include "../apps/morse/morse_card.c"
#include "../apps/morse/morse_run.c"
#include "../app/page_mem.c"

/* @s holds @part */
static int has(const char *s, const char *part)
{
    for (; *s; s++) {
        int i = 0;

        while (part[i] && s[i] == part[i])
            i++;
        if (!part[i])
            return 1;
    }
    return !*part;
}

/* ---- the radio's side, stood in for */
struct radio_state radio;
struct radio_tx_state radio_tx;
static int dsp_replay, replay_words, line_ok = 1, ahead_ms, replay_on;
static int16_t heard[48000 * 30];       /* the sound sent, 48 kHz */
static uint32_t heard_n;
static int log_warns;

void log_write(enum log_level level, const char *tag, const char *fmt, ...)
{
    (void)tag, (void)fmt;
    log_warns += level <= LOG_WARN;
}

void radio_replay_audio(int on)
{
    dsp_replay = on;
    replay_words++;
}

int replay_playing(void)
{
    return replay_on;
}

void play_audio_start(void)
{
}

int play_audio_put(const int16_t *s, int n)
{
    if (!line_ok)
        return 0;
    for (int i = 0; i < n && heard_n < sizeof heard / sizeof heard[0]; i++)
        heard[heard_n++] = s[i];
    ahead_ms += n / 48;
    return n;
}

int play_ahead_ms(void)
{
    return ahead_ms;
}

int card_open(void)
{
    return ic705_dir ? 0 : E_NOCARD;
}

#ifdef MORSE_REAL_LIB
int sbx_cw_ptt(void);                   /* the library's transmit keyer (shackbox_cw.h): never ours */
#endif

/* ---- time: the radio task's 2 ms tick, its 10 ms poll (the DSP playing
 * 10 ms of what it has), the GUI task's poll every 10 ms */
static uint32_t now;
static int tx_seen;                     /* anything of the transmitter's seen on */

static void run_ms(int ms)
{
    for (int i = 0; i < ms; i += 2) {
        now += 2;
        morse_play_tick();
        if (now % 10 == 0) {
            morse_play_poll();
            ahead_ms = ahead_ms > 10 ? ahead_ms - 10 : 0;
            morse_run_poll(now);
#ifdef MORSE_REAL_LIB
            tx_seen |= sbx_cw_ptt() != 0;
#endif
            tx_seen |= radio_tx.on != 0;
        }
    }
}

/* heap blocks while the page is open, nothing else going on: the
 * trainer's work area */
#define OPEN_BLOCKS 1

/* ---- the card */
static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static uint32_t morse_dir;

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f morse.img; mkfs.vfat -C -F 16 morse.img 16384 >/dev/null") || !(fp = fopen("morse.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_write(0, "IC-705", zeros, 512 * v.spc, 0x5B87, 0), 0);
    for (uint32_t i = 0; i < v.root_sectors * 512; i += 32) {
        uint8_t *e = image + v.root_lba * 512 + i;

        if (!memcmp(e, "IC-705     ", 11)) {
            e[11] = 0x10;
            e[28] = e[29] = e[30] = e[31] = 0;
        }
    }
    cache_valid = 0;
    CHECK_EQ(fat_find_in(0, "IC-705", 1, &cluster, &size), 0);
    ic705_dir = cluster;
    CHECK_EQ(sdp_start(), 0);
    CHECK_EQ(sdp_new_dir(SDP_MORSE, &morse_dir), 0);
}

static void put_file(const char *name, const uint8_t *b, uint32_t n)
{
    static uint8_t copy[48 * 1024] __attribute__((aligned(4)));

    memcpy(copy, b, n);
    CHECK_EQ(fat_write(morse_dir, name, copy, n, 0x5D93, 0), 0);
}

/* @name in MORSE into @out (NUL-ended): its size, -1 none */
static int get_file(const char *name, uint8_t *out, uint32_t cap)
{
    uint32_t cl, size;

    if (fat_find_in(morse_dir, name, 0, &cl, &size))
        return -1;
    if (size + 1 > cap)
        return -2;
    CHECK_EQ(fat_load(cl, size, out, cap & ~511u), 0);
    out[size] = 0;
    return (int)size;
}

/* the card's job done at the remote task's turn, then the GUI's poll */
static void card_turn(void)
{
    morse_card_poll();
    run_ms(10);
}

/* ------------------------------------------------------------ the paddle */

static void test_paddle(void)
{
    morse_play_open(0);
    for (int raw = 0; raw < 4; raw++)
        for (int p = 0; p < 4; p++)
            CHECK_EQ(morse_play_paddle(raw, p), p);     /* not practising: the keyer's, as it was */
    morse_play_open(1);
    for (int raw = 0; raw < 4; raw++)
        for (int p = 0; p < 4; p++)
            CHECK_EQ(morse_play_paddle(raw, p), 0);     /* practising: the DSP's keyer sees nothing */
    /* ... and the trainer has it, 2 ms a sample, with the touch keys */
    {
        uint8_t c[8];

        morse_play_contacts(c, sizeof c);
        morse_play_paddle(2, 0);
        morse_play_tick();
        morse_play_paddle(0, 0);
        morse_play_touch(1);
        morse_play_tick();
        morse_play_touch(0);
        CHECK_EQ(morse_play_contacts(c, sizeof c), 2);
        CHECK_EQ(c[0], 2);
        CHECK_EQ(c[1], 1);
    }
    morse_play_open(0);
    morse_play_tick();
    {
        uint8_t c[4];

        CHECK_EQ(morse_play_contacts(c, sizeof c), 0);  /* closed: not sampled */
    }
    CHECK(morse_name_ok("CALLS"));
    CHECK(!morse_name_ok("SCORES"));                    /* the trainer's own file */
    CHECK(!morse_name_ok("TOOLONGNAME"));
    CHECK(!morse_name_ok("bad"));
}

#ifdef MORSE_REAL_LIB

/* ------------------------------------------------------------ Koch */

static int bits(uint64_t m)
{
    int n = 0;

    for (; m; m &= m - 1)
        n++;
    return n;
}

static void test_koch(void)
{
    int chars = sbx_morse_chars(), lo, hi, step, z;
    uint64_t seen = 0;

    CHECK_EQ(sbx_morse_setting_range(SBX_MORSE_KOCH_LESSON, &lo, &hi, &step, &z), 0);
    CHECK_EQ(lo, 1);
    CHECK_EQ(bits(sbx_morse_koch_mask(1)), 2);          /* two to start with */
    for (int l = 2; l <= hi; l++) {
        uint64_t a = sbx_morse_koch_mask(l - 1), b = sbx_morse_koch_mask(l), added = b & ~a;
        char c[12], n[12];
        int i = 0;

        CHECK_EQ(a & ~b, 0);                            /* nothing forgotten */
        CHECK_EQ(bits(added), 1);                       /* one new character a lesson */
        while (i < 64 && !(added >> i & 1))
            i++;
        CHECK(sbx_morse_char(i, c, sizeof c) > 0);
        CHECK(sbx_morse_koch_new(l, n, sizeof n) > 0);
        CHECK_STR(c, n);                                /* the one the lesson says is new */
        CHECK_EQ(seen & added, 0);
        seen |= added;
    }
    CHECK_EQ(bits(sbx_morse_koch_mask(hi)), hi + 1);
    CHECK(hi + 1 <= chars);
    /* letters and digits all in it by the last lesson */
    for (int i = 0; i < chars && i < 64; i++) {
        char c[12];

        sbx_morse_char(i, c, sizeof c);
        if ((c[0] >= 'A' && c[0] <= 'Z' && !c[1]) || (c[0] >= '0' && c[0] <= '9' && !c[1]))
            CHECK(sbx_morse_koch_mask(hi) >> i & 1);
    }
}

/* ------------------------------------------------------------ timing */

/* the tone's runs in heard[]: on/off a millisecond (a block's peak over
 * @thr); into on_at[] / on_ms[], how many */
static int runs(int thr, int *on_at, int *on_ms, int max)
{
    int n = 0, on = 0, start = 0;
    uint32_t blocks = heard_n / 48;

    for (uint32_t b = 0; b <= blocks; b++) {
        int peak = 0;

        for (uint32_t i = b * 48; i < (b + 1) * 48 && i < heard_n; i++)
            peak = abs(heard[i]) > peak ? abs(heard[i]) : peak;
        if (peak > thr && !on) {
            on = 1;
            start = (int)b;
        } else if ((peak <= thr || b == blocks) && on) {
            on = 0;
            if (n < max) {
                on_at[n] = start;
                on_ms[n] = (int)b - start;
            }
            n++;
        }
    }
    return n;
}

/* "PARIS PARIS" at @wpm, characters at @cwpm (0: no Farnsworth) */
static void timing(int wpm, int cwpm)
{
    static int at[64], len[64];
    struct morse_tone t = { wpm, cwpm, 50, 0, 0, 700, 10, 4 };
    int n, unit = 1200 / (cwpm ? cwpm : wpm), word = 60000 / wpm;

    heard_n = 0;
    morse_play_set(&t);
    run_ms(20);
    heard_n = 0;
    CHECK_EQ(morse_play_text("PARIS PARIS"), 0);
    run_ms(100);
    CHECK(dsp_replay);                  /* the DSP plays our sound in place of the receive audio */
    run_ms(2 * word + 1900);
    CHECK(!morse_play_busy());
    n = runs(10 * MORSE_PLAY_LEVEL / 4, at, len, 64);
    CHECK_EQ(n, 28);                                    /* PARIS: 14 elements */
    if (n != 28)
        return;
    /* P .--. : a dot, then a dash */
    CHECK(abs(len[0] - unit) <= 3);
    CHECK(abs(len[1] - 3 * unit) <= 4);
    CHECK(abs((at[1] - at[0]) - 2 * unit) <= 2);        /* the gap in a character: a dot */
    /* the word: P to P, 50 dots at WPM (spacing stretched for Farnsworth) */
    CHECK(abs((at[14] - at[0]) - word) <= word / 33);
    printf("  %2d WPM, characters at %2d: dot %d ms, PARIS %d ms (%d)\n", wpm, cwpm ? cwpm : wpm, len[0],
           at[14] - at[0], word);
}

static void test_timing(void)
{
    morse_play_open(1);
    timing(5, 0);
    timing(13, 0);
    timing(20, 0);
    timing(40, 0);
    timing(10, 20);                     /* Farnsworth: 20 WPM characters, 10 WPM overall */
    timing(5, 18);
    timing(15, 25);
    CHECK(!dsp_replay);                 /* quiet a while: the receive audio back */
    /* not while transmitting, nor over instant replay: quiet, the line given back */
    radio_tx.on = 1;
    CHECK_EQ(morse_play_refused(), STR_MORSE_NOT_TRANSMITTING);
    CHECK_EQ(morse_play_text("TEST"), 0);
    heard_n = 0;
    run_ms(500);
    CHECK_EQ(heard_n, 0);
    CHECK(!dsp_replay);
    CHECK(!morse_play_busy());
    radio_tx.on = 0;
    tx_seen = 0;
    replay_on = 1;
    CHECK_EQ(morse_play_refused(), STR_MORSE_REPLAY_PLAYING);
    replay_on = 0;
    morse_play_open(0);
}

/* ------------------------------------------------------------ keying */

static const char *code(char c)
{
    static const char *const letters[26] = {
        ".-", "-...", "-.-.", "-..", ".", "..-.", "--.", "....", "..", ".---", "-.-", ".-..", "--",
        "-.", "---", ".--.", "--.-", ".-.", "...", "-", "..-", "...-", ".--", "-..-", "-.--", "--..",
    };
    static const char *const digits[10] = {
        "-----", ".----", "..---", "...--", "....-", ".....", "-....", "--...", "---..", "----.",
    };

    if (c >= 'A' && c <= 'Z')
        return letters[c - 'A'];
    if (c >= '0' && c <= '9')
        return digits[c - '0'];
    if (c == '/')
        return "-..-.";
    if (c == '?')
        return "..--..";
    if (c == '.')
        return ".-.-.-";
    if (c == ',')
        return "--..--";
    if (c == '=')
        return "-...-";
    return "";
}

/* @text keyed on the touch key as a straight key at @wpm, the word's end left to the poll */
static void key_text(const char *text, int wpm)
{
    int u = 1200 / wpm;

    for (const char *p = text; *p; p++) {
        if (*p == ' ') {
            run_ms(4 * u);
            continue;
        }
        for (const char *e = code(*p); *e; e++) {
            morse_play_touch(1);
            run_ms(*e == '.' ? u : 3 * u);
            morse_play_touch(0);
            run_ms(u);
        }
        run_ms(2 * u);
    }
}

static void straight_key(int wpm)
{
    CHECK_EQ(sbx_morse_set(SBX_MORSE_KEYER_MODE, 4), 0);
    CHECK_EQ(sbx_morse_set(SBX_MORSE_CHAR_WPM, 0), 0);
    CHECK_EQ(sbx_morse_set(SBX_MORSE_WPM, wpm), 0);
    sbx_morse_key_start();
    morse_run_tone(0);
}

/* the echo's prompt sent and played: 1, or 0 if it never was */
static int prompt_played(void)
{
    for (int i = 0; i < 3000; i++) {
        if (M.e_step == MR_E_LISTEN && !morse_play_busy())
            return 1;
        run_ms(10);
    }
    return 0;
}

/* an answer taken (the step past LISTEN, or the same item sent again) */
static int answered(int asked)
{
    for (int i = 0; i < 1500; i++) {
        if (M.e_last >= 0 && (M.e_step != MR_E_LISTEN || morse_play_busy() || M.e_asked != asked))
            return 1;
        run_ms(10);
    }
    return 0;
}

static void test_echo(void)
{
    int after, step, start_wpm, rights = 0;

    morse_run_open(now);
    card_turn();                        /* the card's settings (none yet): defaults */
    straight_key(20);
    CHECK_EQ(sbx_morse_set(SBX_MORSE_ECHO_ADAPTIVE, 1), 0);
    CHECK_EQ(sbx_morse_set(SBX_MORSE_GROUP_MIN, 2), 0);
    CHECK_EQ(sbx_morse_set(SBX_MORSE_GROUP_MAX, 3), 0);
    CHECK_EQ(sbx_morse_set(SBX_MORSE_CHARSET, 1), 0);
    after = sbx_morse_get(SBX_MORSE_ECHO_AFTER);
    step = sbx_morse_get(SBX_MORSE_ECHO_STEP);
    morse_run_view(MR_ECHO);
    morse_run_start(now);
    CHECK(M.running);
    CHECK(prompt_played());
    start_wpm = M.e_wpm;
    CHECK_EQ(start_wpm, 20);
    /* right ones, keyed at the trainer's speed: the speed goes up after the run */
    for (int k = 0; k < after; k++) {
        int asked = M.e_asked, w = M.e_wpm;
        char item[MR_ITEM];

        format(item, sizeof item, "%s", M.item);
        key_text(item, sbx_morse_get(SBX_MORSE_WPM));
        CHECK(answered(asked));
        CHECK_EQ(M.e_last, 1);
        rights += M.e_last == 1;
        CHECK_EQ(M.e_right, rights);
        CHECK(prompt_played());
        if (k < after - 1)
            CHECK_EQ(M.e_wpm, w);       /* not before the run is complete */
    }
    CHECK_EQ(M.e_wpm, start_wpm + step);
    /* a wrong one: sent again, the speed not raised, no right counted */
    {
        int asked = M.e_asked, w = M.e_wpm, right = M.e_right;
        char wrong[MR_ITEM];

        format(wrong, sizeof wrong, "%s", M.item);
        wrong[0] = wrong[0] == 'E' ? 'T' : 'E';
        key_text(wrong, sbx_morse_get(SBX_MORSE_WPM));
        CHECK(answered(asked));
        CHECK(M.e_last == 0 || M.e_last == 2);
        CHECK_EQ(M.e_right, right);
        CHECK(prompt_played());
        CHECK(M.e_wpm <= w);
    }
    morse_run_stop();
    CHECK(!tx_seen);
    morse_run_close(now);
    card_turn();
}

/* ------------------------------------------------------------ the game */

/* the speed (thousandths a second) of the newest letter falling now */
static int fall_rate(void)
{
    int x, y0 = -1, y1, best = -1;
    char t[16];

    for (int w = 0; w < 1000 && best < 0 && M.running; w++) {     /* (one may not be falling yet) */
        for (int i = 0; i < 8; i++)
            if (sbx_morse_game_letter(i, t, sizeof t, &x, &y1) == 1 && (y0 < 0 || y1 < y0))
                y0 = y1, best = i;
        if (best < 0)
            run_ms(10);
    }
    if (best < 0)
        return -1;
    run_ms(200);
    if (sbx_morse_game_letter(best, t, sizeof t, &x, &y1) != 1)
        return -1;
    return (y1 - y0) * 5;
}

static void test_game(void)
{
    int rate1 = -1, rate2 = -1, cleared_level = 0;
    uint32_t texts0;

    morse_run_open(now);
    card_turn();
    straight_key(30);
    CHECK_EQ(sbx_morse_set(SBX_MORSE_GAME_SPEED, 1), 0);
    CHECK_EQ(sbx_morse_set(SBX_MORSE_KOCH_LESSON, 6), 0);
    morse_run_view(MR_GAME);
    texts0 = morse_play_stats.texts;
    morse_run_start(now);
    CHECK(M.running);
    for (int k = 0; k < 400 && M.running && M.g_level < 3; k++) {
        char t[16], low[16] = "";
        int x, y, ly = -1;

        run_ms(50);
        if (M.g_level == 1 && rate1 < 0)
            rate1 = fall_rate();
        if (M.g_level >= 2 && rate2 < 0 && cleared_level)
            rate2 = fall_rate();
        for (int i = 0; i < 8; i++)
            if (sbx_morse_game_letter(i, t, sizeof t, &x, &y) == 1 && y > ly && strlen(t) == 1)
                ly = y, format(low, sizeof low, "%s", t);
        if (low[0]) {
            int score = M.g_score;

            key_text(low, 30);
            run_ms(7 * 40);             /* the word's end */
            CHECK(M.g_score >= score);
            if (M.g_level >= 2)
                cleared_level = 1;
        }
    }
    printf("  game: level %d, score %d, lives %d; falling %d then %d thousandths a second\n", M.g_level,
           M.g_score, M.g_lives, rate1, rate2);
    CHECK(morse_play_stats.texts > texts0);             /* each new letter played */
    CHECK(M.g_score > 0);                               /* keyed letters cleared */
    CHECK(M.g_level >= 2);                              /* ... and the level went up */
    CHECK(rate1 > 0);
    CHECK(rate2 > rate1);                               /* faster then */
    morse_run_stop();
    CHECK(!tx_seen);
    morse_run_close(now);
    card_turn();
}

/* ------------------------------------------------------------ the card */

static void test_settings(void)
{
    static uint8_t b[4096] __attribute__((aligned(4)));
    int n, wpm, pitch;

    morse_run_open(now);
    CHECK_EQ(morse_card_state(), MORSE_C_BUSY);         /* the card read first */
    card_turn();
    CHECK(M.loaded);
    morse_run_view(MR_SET);
    CHECK_EQ(morse_run_adjust(1, 1), 0);                /* Speed up a step */
    CHECK_EQ(morse_run_adjust(4, 1), 0);                /* Pitch up a step */
    CHECK_EQ(morse_run_adjust(4, 1), 0);
    wpm = sbx_morse_get(SBX_MORSE_WPM);
    pitch = sbx_morse_get(SBX_MORSE_PITCH_HZ);
    /* group length: the shortest never above the longest */
    CHECK_EQ(sbx_morse_set(SBX_MORSE_GROUP_MAX, 3), 0);
    CHECK_EQ(sbx_morse_set(SBX_MORSE_GROUP_MIN, 3), 0);
    CHECK(morse_run_adjust(7, 1) != 0);
    CHECK_EQ(sbx_morse_get(SBX_MORSE_GROUP_MIN), 3);
    morse_run_view(MR_GEN);                             /* leaving SET saves */
    card_turn();
    CHECK((n = get_file(SDP_MORSE_SET, b, sizeof b)) > 0);
    CHECK(get_file(SDP_MORSE_PROG, b, sizeof b) > 0);
    CHECK((n = get_file(SDP_MORSE_SCORE, b, sizeof b)) > 0 && n <= MORSE_SCORES_MAX);
    CHECK(get_file(SDP_MORSE_TMP, b, sizeof b) < 0);    /* none left over */
    CHECK_EQ(host_heap_blocks, OPEN_BLOCKS);    /* the files' buffers the heap's only while a job has them */
    morse_run_close(now);
    card_turn();
    CHECK_EQ(host_heap_blocks, 0);
    /* opened again: the defaults first, then the card's */
    morse_run_open(now);
    CHECK(sbx_morse_get(SBX_MORSE_WPM) != wpm);
    card_turn();
    CHECK_EQ(sbx_morse_get(SBX_MORSE_WPM), wpm);
    CHECK_EQ(sbx_morse_get(SBX_MORSE_PITCH_HZ), pitch);
    CHECK_EQ(sbx_morse_get(SBX_MORSE_GROUP_MIN), 3);
    CHECK_EQ(host_heap_blocks, OPEN_BLOCKS);    /* the load's buffers back once taken */
    morse_run_close(now);
    card_turn();
    /* a damaged file: the defaults, and a note */
    CHECK((n = get_file(SDP_MORSE_SET, b, sizeof b)) > 4);
    b[n / 2] ^= 0x40;
    CHECK_EQ(fat_delete(morse_dir, SDP_MORSE_SET), 0);
    put_file(SDP_MORSE_SET, b, (uint32_t)n);
    morse_run_open(now);
    card_turn();
    CHECK(sbx_morse_get(SBX_MORSE_WPM) != wpm);
    CHECK_EQ(M.note_id, STR_MORSE_SET_DAMAGED);
    morse_run_close(now);
    card_turn();
    /* SCORES.TXT: whole lines, never above its bound however small the room */
    {
        static char t[MORSE_SCORES_MAX + 1];

        for (int cap = 1; cap < 400; cap += 37) {
            int k = morse_scores_text(t, cap);

            CHECK(k < cap);
            CHECK(k == 0 || (t[k - 1] == '\n' && (int)strlen(t) == k));
        }
        CHECK(morse_scores_text(t, sizeof t) <= MORSE_SCORES_MAX);
    }
}

static void test_files(void)
{
    static uint8_t big[40 * 1024];
    static const char good[] = "# calls for practice\nW1XQZ\nK4ABJ\n\nVE3QPT\n";
    static const char bad_byte[] = "CQ CQ\nDE W1XQZ\nTHIS \x01 LINE\n";
    char long_line[200];
    size_t used;

    memset(big, 'E', sizeof big);
    for (size_t i = 40; i < sizeof big; i += 41)
        big[i] = '\n';
    put_file("BIG.TXT", big, sizeof big);
    put_file("GOOD.TXT", (const uint8_t *)good, sizeof good - 1);
    put_file("BADBYTE.TXT", (const uint8_t *)bad_byte, sizeof bad_byte - 1);
    memset(long_line, 'A', sizeof long_line);
    memcpy(long_line, "OK\n", 3);
    put_file("LONGLINE.TXT", (const uint8_t *)long_line, sizeof long_line);

    morse_run_open(now);
    card_turn();
    /* too big: refused before it is read (nothing taken from the heap) */
    used = host_heap_used;
    morse_card_read("BIG");
    morse_card_poll();
    CHECK_EQ(morse_card_state(), MORSE_C_TOOBIG);
    CHECK_EQ(host_heap_used, used);
    run_ms(10);
    CHECK_EQ(M.note_id, STR_MORSE_FILE_TOO_BIG_CARD);
    /* good: lent to the trainer, its items counted (the comment and blank skipped) */
    format(M.file_name, sizeof M.file_name, "GOOD");
    morse_card_read("GOOD");
    card_turn();
    CHECK_EQ(M.file_items, 3);
    CHECK(has(M.note, "GOOD"));
    M.kind = MR_K_FILE;
    morse_run_view(MR_GEN);
    morse_run_start(now);
    CHECK(M.running);
    run_ms(5000);
    CHECK(has(M.shown, "W1XQZ"));               /* the file's first item, shown once played */
    morse_run_stop();
    /* a byte that is not text: refused with its line, the heap given back */
    format(M.file_name, sizeof M.file_name, "BADBYTE");
    morse_card_read("BADBYTE");
    card_turn();
    CHECK_EQ(M.file_items, 0);
    CHECK(has(M.note, "BADBYTE"));
    CHECK(has(M.note, "line 3:"));
    CHECK(has(M.note, tr(STR_MORSE_FILE_NOT_TEXT)));
    CHECK_EQ(host_heap_blocks, OPEN_BLOCKS);
    /* a line too long: refused, its reason said */
    format(M.file_name, sizeof M.file_name, "LONGLINE");
    morse_card_read("LONGLINE");
    card_turn();
    CHECK_EQ(M.file_items, 0);
    CHECK(has(M.note, tr(STR_MORSE_FILE_LONG_LINE)));
    /* FILE on the page: the card's files listed, the first one read */
    morse_run_file_next();
    card_turn();
    card_turn();
    CHECK(M.file_name[0] != 0);
    morse_run_close(now);
    card_turn();
    CHECK_EQ(host_heap_blocks, 0);      /* the file's memory given back on close */
    CHECK(!tx_seen);
}

/* ------------------------------------------------------------ the book */

/* the radio task's card turn every 10 ms too (the book's pieces) */
static void run_card_ms(int ms)
{
    for (int i = 0; i < ms; i += 10) {
        morse_card_poll();
        run_ms(10);
    }
}

#define BOOK_N 60                       /* sentences in BOOK.TXT, a chapter each 10 */
static char book_txt[8192];
static int book_len;
static uint32_t book_off[BOOK_N + 1];   /* each sentence's (1..BOOK_N) offset */

/* BOOK.TXT: original made-up text, "CHAPTER n" lines and numbered sentences */
static void make_book(void)
{
    int n = 0;

    for (int i = 1; i <= BOOK_N; i++) {
        if (i % 10 == 1)
            n += format(book_txt + n, (int)sizeof book_txt - n, "%sCHAPTER %d\r\n\r\n", i > 1 ? "\r\n" : "",
                        i / 10 + 1);
        book_off[i] = (uint32_t)n;
        n += format(book_txt + n, (int)sizeof book_txt - n, "The van number %d rolled on, east. ", i);
        if (i % 3 == 0)
            n += format(book_txt + n, (int)sizeof book_txt - n, "\r\n");
    }
    book_len = n;
    put_file("BOOK.TXT", (const uint8_t *)book_txt, (uint32_t)n);
    put_file("SHORT.TXT", (const uint8_t *)"Only one. Then two.\r\n", 22);
}

/* the sentence starting at @off: the number in it, 0 if none of ours */
static int book_sentence_at(uint32_t off)
{
    for (int i = 1; i <= BOOK_N; i++)
        if (book_off[i] == off)
            return i;
    return 0;
}

/* BOOK picked again until @name is the book (the card's list order is its own) */
static int pick_book(const char *name)
{
    for (int k = 0; k < 20; k++) {
        if (!strcmp(M.b_name, name))
            return 1;
        morse_run_book_next();
        card_turn();
        card_turn();
    }
    return 0;
}

/* played until a new sentence is sounding: its number (-1 none in @ms) */
static int next_sentence(int ms)
{
    uint32_t was = M.b_sounding ? M.b_start : 0xFFFFFFFFu;
    int wait_quiet = M.b_sounding;

    for (int t = 0; t < ms; t += 10) {
        run_card_ms(10);
        if (wait_quiet && !M.b_sounding)
            wait_quiet = 0;
        if (!wait_quiet && M.b_sounding && (M.b_start != was || !M.running))
            return book_sentence_at(M.b_start) ? book_sentence_at(M.b_start) : (int)M.b_start + 1000;
        if (!wait_quiet && M.b_sounding)
            return book_sentence_at(M.b_start);
    }
    return -1;
}

static void test_book(void)
{
    static uint8_t b[512] __attribute__((aligned(4)));
    char want[64], t[MORSE_MARK_MAX + 1];
    uint32_t texts0, at;
    int k, n, seen = 0, in_order = 1;

    make_book();
    CHECK(book_len > 3 * MORSE_CHUNK);  /* several pieces from the card */
    morse_run_open(now);
    card_turn();
    CHECK_EQ(sbx_morse_set(SBX_MORSE_WPM, 60), 0);
    CHECK_EQ(sbx_morse_set(SBX_MORSE_CHAR_WPM, 0), 0);
    morse_run_tone(0);
    morse_run_view(MR_BOOK);
    morse_run_start(now);
    CHECK(!M.running);                  /* no book picked yet: said so */
    CHECK_EQ(M.note_id, STR_MORSE_BOOK_PICK);
    CHECK(pick_book("BOOK"));
    CHECK_EQ(M.b_start, 0u);
    texts0 = morse_play_stats.texts;
    morse_run_start(now);
    CHECK(M.running);
    /* the heading, then sentences 1, 2, 3 ... in order, past the first pieces */
    for (k = 0; k < 12000 && seen < 30; k++) {
        run_card_ms(50);
        if (M.b_sounding && book_sentence_at(M.b_start) == seen + 1) {
            format(want, sizeof want, "THE VAN NUMBER %d ROLLED ON, EAST.", seen + 1);
            if (strcmp(M.b_text, want))
                in_order = 0;
            seen++;
        } else if (M.b_sounding && book_sentence_at(M.b_start) > seen + 1) {
            in_order = 0;
        }
    }
    CHECK_EQ(seen, 30);
    CHECK(in_order);
    CHECK(book_off[30] > 2 * MORSE_CHUNK);
    CHECK_EQ(M.b_chapter, 3);           /* CHAPTER 3 came before sentence 21 */
    CHECK(morse_play_stats.texts >= texts0 + 30);
    /* PAUSE: quiet at once; BOOK.MRK says where */
    at = M.b_start;
    morse_run_stop();
    CHECK(!M.running);
    CHECK_EQ(M.note_id, STR_MORSE_BOOK_PAUSED);
    run_card_ms(100);
    CHECK(!morse_play_busy());
    CHECK((n = get_file(SDP_MORSE_MARK, b, sizeof b)) > 0);
    format(t, sizeof t, "BOOK %u %d\r\n", (unsigned)at, M.b_chapter);
    CHECK(n > 0 && !strcmp((char *)b, t));
    /* PLAY: that sentence again */
    morse_run_start(now);
    CHECK_EQ(next_sentence(20000), book_sentence_at(at));
    /* BACK while playing: the one before */
    morse_run_book_back();
    CHECK_EQ(next_sentence(20000), book_sentence_at(at) - 1);
    /* BACK while paused, twice: two before */
    morse_run_stop();
    morse_run_book_back();
    morse_run_book_back();
    CHECK_EQ(M.b_start, book_off[book_sentence_at(at) - 3]);
    morse_run_start(now);
    CHECK_EQ(next_sentence(20000), book_sentence_at(at) - 3);
    at = M.b_start;
    morse_run_close(now);               /* where it is, saved with the rest */
    card_turn();
    CHECK(get_file(SDP_MORSE_MARK, b, sizeof b) > 0);
    format(t, sizeof t, "BOOK %u %d\r\n", (unsigned)at, 3);
    CHECK(!strcmp((char *)b, t));
    CHECK_EQ(host_heap_blocks, 0);
    /* opened again: the book and its place from BOOK.MRK */
    morse_run_open(now);
    card_turn();
    CHECK(!strcmp(M.b_name, "BOOK"));
    CHECK_EQ(M.b_start, at);
    CHECK_EQ(M.b_chapter, 3);
    morse_run_view(MR_BOOK);
    morse_run_start(now);
    CHECK_EQ(next_sentence(20000), book_sentence_at(at));
    CHECK_EQ(M.b_chapter, 3);
    /* a piece asked, then a jump before the card read it: that piece not
     * taken (it belongs to the old place), the new place's read instead */
    morse_run_stop();
    M.b_start = book_off[40];
    morse_run_start(now);
    run_ms(10);                         /* the GUI's turns (BOOK.MRK first): a piece asked */
    for (int i = 0; i < 5 && !M.b_wait; i++) {
        morse_card_poll();
        run_ms(10);
    }
    CHECK(M.b_wait);
    CHECK_EQ(morse_card_state(), MORSE_C_BUSY);     /* ... not read yet */
    CHECK_EQ(M.b_asked, book_off[40]);
    morse_run_stop();
    M.b_start = book_off[5];
    M.b_chapter = 1;
    morse_run_start(now);
    CHECK_EQ(next_sentence(20000), 5);
    CHECK(!strcmp(M.b_text, "THE VAN NUMBER 5 ROLLED ON, EAST."));
    /* a short book to its end: said; PLAY then from its start */
    CHECK(pick_book("SHORT"));
    CHECK_EQ(M.b_start, 0u);            /* not the other book's place */
    morse_run_start(now);
    for (k = 0; k < 3000 && M.running; k++)
        run_card_ms(10);
    CHECK(!M.running);
    CHECK(M.b_end);
    CHECK_EQ(M.note_id, STR_MORSE_BOOK_END);
    CHECK(!strcmp(M.b_text, "THEN TWO."));
    morse_run_start(now);
    CHECK(M.running);
    CHECK_EQ(next_sentence(20000), 1000);       /* offset 0: "ONLY ONE." */
    CHECK(!strcmp(M.b_text, "ONLY ONE."));
    morse_run_stop();
    morse_run_close(now);
    card_turn();
    CHECK_EQ(host_heap_blocks, 0);
    CHECK(!tx_seen);
}

/* ------------------------------------------------------------ the trainer's memory */

static void test_work(void)
{
    static uint8_t b[4096] __attribute__((aligned(4))), b2[4096] __attribute__((aligned(4)));
    static const int views[] = { MR_GEN, MR_ECHO, MR_KOCH, MR_GAME, MR_BOOK, MR_SET };
    struct morse_tone t = { 20, 0, 50, 0, 0, 700, 5, 4 };
    size_t used = host_heap_used;
    int blocks = host_heap_blocks, full, n, n2, k, cs;

    /* closed: nothing lent, the library refuses */
    CHECK(!morse_run_ready());
    CHECK_EQ(sbx_morse_get(SBX_MORSE_WPM), -1);
    /* open: the work area from the heap, the trainer works */
    morse_run_open(now);
    CHECK(morse_run_ready());
    CHECK_EQ(host_heap_blocks, blocks + 1);
    CHECK(host_heap_used >= used + sbx_morse_work_size());
    CHECK(sbx_morse_get(SBX_MORSE_WPM) > 0);
    card_turn();
    CHECK(M.loaded);
    morse_run_close(now);
    card_turn();
    /* closed: given back, and the library refuses again */
    CHECK_EQ(host_heap_blocks, blocks);
    CHECK_EQ(host_heap_used, used);
    CHECK(!morse_run_ready());
    CHECK_EQ(sbx_morse_get(SBX_MORSE_WPM), -1);
    /* opened and closed many times: no leak */
    for (int i = 0; i < 20; i++) {
        morse_run_open(now);
        card_turn();
        morse_run_close(now);
        card_turn();
    }
    CHECK_EQ(host_heap_blocks, blocks);
    CHECK_EQ(host_heap_used, used);

    /* a full heap (no block big enough): the page says so; nothing is
     * practised, read from the card or saved over its files */
    n = get_file(SDP_MORSE_SET, b, sizeof b);
    CHECK(n > 0);
    host_heap_largest = sbx_morse_work_size();  /* (heap_room wants a little more) */
    full = host_heap_full;
    cs = morse_card_state();            /* (the last close's save, as it was left) */
    morse_run_open(now);
    CHECK(!morse_run_ready());
    CHECK_EQ(M.note_id, STR_MORSE_NO_ROOM);
    CHECK_EQ(host_heap_blocks, blocks);
    CHECK_EQ(host_heap_full, full);     /* asked first: the malloc-failed hook never reached */
    CHECK_EQ(morse_card_state(), cs);   /* the card not asked */
    CHECK_EQ(morse_play_paddle(3, 3), 0);   /* the paddle still kept from the DSP's keyer */
    for (unsigned v = 0; v < sizeof views / sizeof views[0]; v++) {
        morse_run_view(views[v]);
        morse_run_start(now);
        CHECK(!M.running);
        CHECK_EQ(M.note_id, STR_MORSE_NO_ROOM);
        run_ms(100);
    }
    CHECK_EQ(morse_run_adjust(1, 1), -1);
    morse_run_koch(1);
    morse_run_kind_next();
    morse_run_file_next();
    morse_run_book_next();
    CHECK_EQ(M.note_id, STR_MORSE_NO_ROOM);
    CHECK_EQ(morse_card_state(), cs);
    run_ms(500);
    CHECK(!morse_play_busy());
    morse_run_close(now);
    card_turn();
    card_turn();
    CHECK_EQ(host_heap_blocks, blocks);
    CHECK_EQ(host_heap_full, full);
    n2 = get_file(SDP_MORSE_SET, b2, sizeof b2);
    CHECK_EQ(n2, n);
    CHECK(n2 == n && !memcmp(b, b2, (unsigned)n));  /* the card's settings as they were */
    host_heap_largest = (size_t)-1;
    /* room again: it works */
    morse_run_open(now);
    CHECK(morse_run_ready());
    card_turn();
    CHECK(M.loaded);
    morse_run_close(now);
    card_turn();
    CHECK_EQ(host_heap_blocks, blocks);

    /* the start-up greeting (morse_play_greet, with the page closed) plays
     * on the side tone alone: no work area lent, nothing taken */
    heard_n = 0;
    CHECK_EQ(morse_play_greet("HI", &t), 0);
    CHECK(morse_play_greeting());
    for (k = 0; k < 1000 && morse_play_greeting(); k++) {
        run_ms(10);
        CHECK_EQ(host_heap_blocks, blocks);
    }
    CHECK(!morse_play_greeting());
    CHECK(heard_n > 0);
    CHECK_EQ(host_heap_blocks, blocks);
    CHECK_EQ(sbx_morse_get(SBX_MORSE_WPM), -1);
    CHECK(!tx_seen);
}

#endif

int main(void)
{
    test_paddle();
#ifdef MORSE_REAL_LIB
    make_card();
    test_koch();
    test_timing();
    test_echo();
    test_game();
    test_settings();
    test_files();
    test_book();
    test_work();
    CHECK(!tx_seen);                    /* nothing of the transmitter's, ever */
#else
    printf("test_morse: shackbox-modes' PC build with the Morse trainer not found: the paddle only\n");
#endif
    return check_done("test_morse");
}

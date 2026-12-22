/* The screen simulator's Morse trainer and side tone (docs/SIMULATOR.md):
 * a stand-in for shackbox-modes' (include/shackbox_morse.h, the side tone
 * in shackbox_cw.h), which the simulator does not link. Small and simple,
 * for the screens only: settings with their ranges, a few canned practice
 * items, an echo that compares text, a game whose letters fall at a fixed
 * pace, and a side tone that is "busy" for a time per character. Its
 * character order is a stand-in, not the library's Koch order; the radio
 * and the host test (tests/test_morse.c) use the library. Nothing here
 * keys or makes sound. */
#include <stddef.h>
#include <stdint.h>
/* no <string.h>: lib.h has what this uses, and the host test
 * (tests/test_morse.c without the library) builds it with lib.c's
 * names (-Dmemset=lib_memset ...), which clash with the C library's
 * 64-bit size_t; the simulator takes string.h in sim_pre.h */
#include "lib.h"
#include "shackbox_cw.h"
#include "shackbox_morse.h"

#define N_SET 43

static const struct { int16_t lo, hi, step, def, zero_ok; } range[N_SET] = {
    [SBX_MORSE_KEYER_MODE] = { 0, 4, 1, 1, 0 },     [SBX_MORSE_WPM] = { 5, 60, 1, 20, 0 },
    [SBX_MORSE_CHAR_WPM] = { 5, 60, 1, 0, 1 },      [SBX_MORSE_WEIGHT] = { 25, 75, 1, 50, 0 },
    [SBX_MORSE_PITCH_HZ] = { 300, 1200, 10, 700, 0 }, [SBX_MORSE_VOLUME] = { 0, 10, 1, 5, 0 },
    [SBX_MORSE_TONE_RISE_MS] = { 1, 9, 1, 4, 0 },  [SBX_MORSE_LATCH_DIT_PCT] = { 0, 100, 5, 50, 0 },
    [SBX_MORSE_LATCH_DAH_PCT] = { 0, 100, 5, 50, 0 }, [SBX_MORSE_LATENCY] = { 0, 7, 1, 4, 0 },
    [SBX_MORSE_AUTOCHAR] = { 2, 4, 1, 0, 1 },       [SBX_MORSE_PADDLE_REVERSE] = { 0, 1, 1, 0, 0 },
    [SBX_MORSE_EXTRA_CHAR_GAP] = { 0, 42, 1, 0, 0 }, [SBX_MORSE_EXTRA_WORD_GAP] = { 0, 98, 1, 0, 0 },
    [SBX_MORSE_KOCH_LESSON] = { 1, 52, 1, 1, 0 },   [SBX_MORSE_KOCH_ORDER] = { 0, 1, 1, 0, 0 },
    [SBX_MORSE_CHARSET] = { 1, 15, 1, 1, 0 },       [SBX_MORSE_GROUP_MIN] = { 1, 6, 1, 5, 0 },
    [SBX_MORSE_GROUP_MAX] = { 1, 6, 1, 5, 0 },      [SBX_MORSE_WORD_MAX] = { 2, 8, 1, 0, 1 },
    [SBX_MORSE_CALL_MAX] = { 3, 6, 1, 0, 1 },       [SBX_MORSE_ABBREV_MAX] = { 2, 6, 1, 0, 1 },
    [SBX_MORSE_CALL_REGION] = { 0, 6, 1, 0, 0 },    [SBX_MORSE_MAX_WORDS] = { 5, 250, 5, 0, 1 },
    [SBX_MORSE_EACH_TWICE] = { 0, 1, 1, 0, 0 },     [SBX_MORSE_STOP_NEXT_REP] = { 0, 1, 1, 0, 0 },
    [SBX_MORSE_DISPLAY] = { 0, 2, 1, 2, 0 },        [SBX_MORSE_UPPER_CASE] = { 0, 1, 1, 1, 0 },
    [SBX_MORSE_ECHO_REPEATS] = { 0, 7, 1, 3, 0 },   [SBX_MORSE_ECHO_ADAPTIVE] = { 0, 1, 1, 1, 0 },
    [SBX_MORSE_ECHO_STEP] = { 1, 5, 1, 1, 0 },      [SBX_MORSE_ECHO_AFTER] = { 1, 10, 1, 3, 0 },
    [SBX_MORSE_ECHO_MAX_WPM] = { 5, 60, 1, 0, 1 },  [SBX_MORSE_ECHO_THINK_S] = { 0, 20, 1, 5, 0 },
    [SBX_MORSE_ECHO_PROMPT] = { 0, 2, 1, 0, 0 },    [SBX_MORSE_CONFIRM_TONE] = { 0, 1, 1, 1, 0 },
    [SBX_MORSE_BOOST_PRACTICE] = { 0, 2, 1, 0, 0 }, [SBX_MORSE_RANDOMIZE_FILE] = { 0, 9, 1, 0, 0 },
    [SBX_MORSE_GAME_SPEED] = { 1, 10, 1, 3, 0 },    [SBX_MORSE_QSO_KIND] = { 0, 2, 1, 0, 0 },
    [SBX_MORSE_QSO_LEVEL] = { 0, 2, 1, 0, 0 },      [SBX_MORSE_CONTEST_EXCH] = { 0, 1, 1, 0, 0 },
    [SBX_MORSE_KEEP_STATS] = { 0, 1, 1, 1, 0 },
};
static int val[N_SET];
static const char order[] = "ETAINOSHRDLUCMFWYPGBVKJXQZ0123456789";    /* a stand-in order */

void sbx_morse_defaults(void)
{
    for (int i = 0; i < N_SET; i++)
        val[i] = range[i].def;
}

/* the work area: the stand-in keeps its few values in statics, so it only
 * checks the memory as the library does and starts from the defaults (the
 * library's trainer, lent, starts so) */
static void *lent;

uint32_t sbx_morse_work_size(void)
{
    return 64;
}

int sbx_morse_work_init(void *mem, uint32_t len)
{
    if (!mem)
        return -1;
    if (len < sbx_morse_work_size())
        return -2;
    if (lent)
        return -3;
    lent = mem;
    sbx_morse_defaults();
    return 0;
}

void sbx_morse_work_done(void)
{
    lent = 0;
}

int sbx_morse_set(int id, int v)
{
    if (id < 0 || id >= N_SET)
        return -1;
    if (!(v == 0 && range[id].zero_ok) && (v < range[id].lo || v > range[id].hi))
        return -2;
    if ((id == SBX_MORSE_CHAR_WPM && v && v < val[SBX_MORSE_WPM]) ||
        (id == SBX_MORSE_GROUP_MIN && v > val[SBX_MORSE_GROUP_MAX]) ||
        (id == SBX_MORSE_GROUP_MAX && v < val[SBX_MORSE_GROUP_MIN]))
        return -3;
    val[id] = v;
    return 0;
}

int sbx_morse_get(int id)
{
    return id >= 0 && id < N_SET ? val[id] : -1;
}

int sbx_morse_setting_range(int id, int *lo, int *hi, int *step, int *zero_ok)
{
    if (id < 0 || id >= N_SET)
        return -1;
    *lo = range[id].lo, *hi = range[id].hi, *step = range[id].step, *zero_ok = range[id].zero_ok;
    return 0;
}

int sbx_morse_settings_save(uint8_t *out, int cap)
{
    if (cap < N_SET + 2)
        return -1;
    out[0] = 'S', out[1] = N_SET;
    for (int i = 0; i < N_SET; i++)
        out[2 + i] = (uint8_t)(val[i] / 10);    /* (a stand-in: not the library's file) */
    return N_SET + 2;
}

int sbx_morse_settings_load(const uint8_t *b, int n)
{
    return n > 0 && b ? 0 : 2;
}

int sbx_morse_progress_save(uint8_t *out, int cap)
{
    if (cap < 4)
        return -1;
    memcpy(out, "SIMP", 4);
    return 4;
}

int sbx_morse_progress_load(const uint8_t *b, int n)
{
    return n == 4 && b ? 0 : -1;
}

int sbx_morse_chars(void)
{
    return (int)sizeof order - 1;
}

int sbx_morse_char(int i, char *out, int cap)
{
    if (i < 0 || i >= sbx_morse_chars() || cap < 2)
        return -1;
    out[0] = order[i], out[1] = 0;
    return 1;
}

uint64_t sbx_morse_koch_mask(int lesson)
{
    int n = lesson + 1 > sbx_morse_chars() ? sbx_morse_chars() : lesson + 1;

    return n >= 64 ? ~0ull : (1ull << n) - 1;
}

int sbx_morse_koch_new(int lesson, char *out, int cap)
{
    return sbx_morse_char(lesson < 1 ? 1 : lesson, out, cap);
}

int sbx_morse_char_stats(int i, int *tries, int *misses)
{
    *tries = *misses = 0;
    return i >= 0 && i < sbx_morse_chars() ? 0 : -1;
}

static int best[6] = { 140, 24, 31, 0, 0, 0 }, koch_lvl = 6;

int sbx_morse_best(int slot)
{
    return slot >= 0 && slot < 6 ? best[slot] : -1;
}

int sbx_morse_koch_level(void)
{
    return koch_lvl;
}

void sbx_morse_add_minutes(int min)
{
    (void)min;
}

/* ---- practice text */
static int gen_kind, gen_n;

int sbx_morse_gen_start(int kind, uint32_t seed, int koch_only)
{
    (void)seed, (void)koch_only;
    gen_kind = kind;
    gen_n = 0;
    return 0;
}

int sbx_morse_gen_next(char *out, int cap)
{
    static const char *const groups[] = { "KMRSU", "TAEIN", "OSHRD", "LUCMF", "WYPGB" };
    static const char *const calls[] = { "W1XQZ", "K4ABJ", "VE3QPT", "N7MRW", "AA9KZ" };
    static const char *const words[] = { "THE", "RADIO", "ANTENNA", "WEATHER", "SIGNAL" };
    const char *const *l = gen_kind == SBX_MORSE_GEN_CALLS ? calls : gen_kind == SBX_MORSE_GEN_WORDS ? words : groups;

    format(out, cap, "%s", l[gen_n++ % 5]);
    return (int)strlen(out);
}

static int file_err_line;

int sbx_morse_file_lend(const uint8_t *data, int len)
{
    int lines = 0;

    if (len > 32768)
        return -1;
    if (len <= 0 || !data)
        return -2;
    for (int i = 0; i < len; i++) {
        if (data[i] == '\n')
            lines++;
        else if (data[i] < 9 || data[i] > 126) {
            file_err_line = lines + 1;
            return -5;
        }
    }
    return lines + 1;
}

int sbx_morse_file_error_line(void)
{
    return file_err_line;
}

void sbx_morse_file_release(void)
{
}

/* ---- echo */
static char echo_item[48];
static int echo_wpm = 20;

void sbx_morse_echo_start(void)
{
    echo_wpm = val[SBX_MORSE_WPM];
}

int sbx_morse_echo_prompt(const char *item)
{
    format(echo_item, sizeof echo_item, "%s", item);
    return 0;
}

int sbx_morse_echo_answer(const char *text)
{
    if (!strcmp(text, echo_item)) {
        echo_wpm++;
        return 1;
    }
    return 0;
}

int sbx_morse_echo_wpm(void)
{
    return echo_wpm;
}

/* ---- keys: the tone follows the contacts; no decoding here */
void sbx_morse_key_start(void)
{
}

int sbx_morse_key_tick(int dit, int dah)
{
    return dit || dah;
}

void sbx_morse_key_flush(void)
{
}

int sbx_morse_key_read(char *out, int cap)
{
    if (cap > 0)
        out[0] = 0;
    return 0;
}

/* ---- falling letters: five letters falling at a fixed pace */
static int game_on, game_ms;

void sbx_morse_game_start(uint32_t seed)
{
    (void)seed;
    game_on = 1;
    game_ms = 0;
}

void sbx_morse_game_tick(int ms)
{
    game_ms += ms;
}

int sbx_morse_game_key(const char *text)
{
    (void)text;
    return -1;
}

int sbx_morse_game_letter(int i, char *out, int cap, int *x, int *y)
{
    static const char l[] = "KMRSU";
    int fall;

    if (!game_on || i < 0 || i > 7)
        return -1;
    if (i >= 5)
        return 0;
    fall = (game_ms / 10 + i * 190) % 1000;
    format(out, cap, "%c", l[i]);
    if (x)
        *x = 80 + i * 200;
    if (y)
        *y = fall;
    return 1;
}

int sbx_morse_game_event(int *a, int *b)
{
    (void)a, (void)b;
    return 0;
}

int sbx_morse_game_status(int *score, int *lives, int *level)
{
    if (!game_on)
        return -1;
    *score = game_ms / 100;
    *lives = 3;
    *level = 1 + game_ms / 20000;
    return 0;
}

int sbx_morse_record_scores(void)
{
    return 0;
}

/* ---- the audiobook: sentences end at ". ", "? ", "! " or a line end;
 * a line starting "CHAPTER" counts a chapter. Upper case, other bytes
 * kept if printable. A stand-in only (the library's rules are its own). */
static char bk_cur[201];
static int bk_n, bk_ready, bk_chapter, bk_heading, bk_line_start = 1, bk_punct;
static uint64_t bk_pos, bk_start;

void sbx_morse_book_start(uint64_t offset, int chapter)
{
    bk_pos = bk_start = offset;
    bk_chapter = chapter;
    bk_n = bk_ready = bk_heading = bk_punct = 0;
    bk_line_start = 1;
}

static void bk_end(void)
{
    while (bk_n && bk_cur[bk_n - 1] == ' ')
        bk_n--;
    bk_cur[bk_n] = 0;
    if (bk_n)
        bk_ready = 1;
}

int sbx_morse_book_push(const uint8_t *data, int len)
{
    int used = 0;

    if (!data || len < 0)
        return -1;
    while (used < len && !bk_ready) {
        char c = (char)data[used++];
        uint64_t at = bk_pos++;

        if (c == '\r')
            continue;
        if (c == '\n') {
            bk_line_start = 1;
            if (bk_heading || bk_punct)
                bk_end();
            else if (bk_n && bk_cur[bk_n - 1] != ' ')
                bk_cur[bk_n++] = ' ';
            bk_punct = 0;
            continue;
        }
        if (bk_line_start && c == 'C' && used + 6 <= len && !memcmp(data + used - 1, "CHAPTER", 7)) {
            if (bk_n)
                bk_end();
            bk_chapter++;
            bk_heading = 1;
        } else if (bk_line_start) {
            bk_heading = 0;
        }
        bk_line_start = 0;
        if (c == ' ' && bk_punct) {
            bk_end();
            bk_punct = 0;
            continue;
        }
        if (c < ' ' || c > '~' || (c == ' ' && !bk_n))
            continue;
        if (!bk_n)
            bk_start = at;
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 32);
        bk_punct = c == '.' || c == '?' || c == '!';
        if (bk_n < 200)
            bk_cur[bk_n++] = c;
        if (bk_n >= 200)
            bk_end();
    }
    return used;
}

void sbx_morse_book_finish(void)
{
    bk_end();
}

int sbx_morse_book_sentence(char *out, int cap, uint64_t *start, int *chapter, int *heading)
{
    if (!out || cap <= 200)
        return -1;
    out[0] = 0;
    if (!bk_ready)
        return 0;
    memcpy(out, bk_cur, (size_t)bk_n + 1);
    if (start)
        *start = bk_start;
    if (chapter)
        *chapter = bk_chapter;
    if (heading)
        *heading = bk_heading;
    bk_ready = 0;
    bk_n = 0;
    return (int)strlen(out);
}

int sbx_morse_book_back(int n, uint64_t *start, int *chapter)
{
    (void)n, (void)start, (void)chapter;
    return 0;
}

int sbx_morse_book_chapter(int chapter, uint64_t *start)
{
    (void)chapter, (void)start;
    return 0;
}

/* ---- the side tone: busy 60 ms a character */
static int tone_left;

int sbx_cw_sidetone_start(int rate, int pitch, int wpm, int level)
{
    (void)rate, (void)pitch, (void)wpm, (void)level;
    tone_left = 0;
    return 0;
}

void sbx_cw_sidetone_set_rise_ms(int ms)
{
    (void)ms;
}

int sbx_cw_sidetone_set_timing(int wpm, int char_wpm, int weight, int ec, int ew)
{
    (void)wpm, (void)char_wpm, (void)weight, (void)ec, (void)ew;
    return 0;
}

int sbx_cw_sidetone_send(const char *text)
{
    int n = (int)strlen(text);

    tone_left += n * 48 * 60;
    return n;
}

int sbx_cw_sidetone_read(short *out, int n)
{
    int k = tone_left < n ? tone_left : n;

    memset(out, 0, (size_t)n * sizeof *out);
    tone_left -= k;
    return k;
}

int sbx_cw_sidetone_busy(void)
{
    return tone_left > 0;
}

void sbx_cw_sidetone_stop(void)
{
    tone_left = 0;
}

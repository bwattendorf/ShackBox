/* MENU > DIGITAL > MORSE's workings: see morse_run.h. NEVER TRANSMITS:
 * sound through morse_play.h (the speaker's side tone) only; nothing here
 * names a transmit entry point (tools/test_tx_paths.py checks). */
#include "FreeRTOS.h"
#include "heap_room.h"
#include "lang.h"
#include "lib.h"
#include "morse_card.h"
#include "morse_play.h"
#include "morse_run.h"
#include "page_mem.h"
#include "shackbox_morse.h"

struct morse_run morse_run;
#define M morse_run

static uint32_t poll_last;               /* the last poll's time, ms */

/* the page's memory, one block from the heap while it is open (0 when
 * the heap had not the room: the page says so): the poll's key buffers,
 * then the library's trainer state (sbx_morse_work_*) at LIB_AT */
struct keys_mem {
    uint8_t c[MORSE_PLAY_RING];         /* the contacts since the last poll */
    uint8_t tone[2 * MORSE_PLAY_RING];  /* the keyer's tone, 1 ms a step */
};
#define LIB_AT ((sizeof(struct keys_mem) + 7) & ~(size_t)7)
static void *work;

/* the book: BOOK.MRK as read (one book's place: the last one played) and
 * the piece of the book the card read last (its buffer, morse_card.c's) */
static char mark_name[9];
static uint32_t mark_off;
static int mark_ch;
static const uint8_t *book_data;

const int morse_run_set_ids[MR_SET_ROWS] = {
    SBX_MORSE_KEYER_MODE, SBX_MORSE_WPM, SBX_MORSE_CHAR_WPM, SBX_MORSE_WEIGHT, SBX_MORSE_PITCH_HZ,
    SBX_MORSE_VOLUME, SBX_MORSE_KOCH_LESSON, SBX_MORSE_GROUP_MIN, SBX_MORSE_GROUP_MAX, SBX_MORSE_CHARSET,
    SBX_MORSE_ECHO_REPEATS, SBX_MORSE_ECHO_ADAPTIVE, SBX_MORSE_ECHO_STEP, SBX_MORSE_ECHO_AFTER,
    SBX_MORSE_GAME_SPEED,
};

static const uint16_t row_names[MR_SET_ROWS] = {
    STR_MORSE_ROW_KEYER, STR_MORSE_ROW_WPM, STR_MORSE_ROW_FARNSWORTH, STR_MORSE_ROW_WEIGHT,
    STR_MORSE_ROW_PITCH, STR_MORSE_ROW_VOLUME, STR_MORSE_ROW_KOCH, STR_MORSE_ROW_GROUP_MIN,
    STR_MORSE_ROW_GROUP_MAX, STR_MORSE_ROW_CHARSET, STR_MORSE_ROW_ECHO_REPEATS, STR_MORSE_ROW_ECHO_SPEEDUP,
    STR_MORSE_ROW_ECHO_STEP, STR_MORSE_ROW_ECHO_AFTER, STR_MORSE_ROW_GAME_SPEED,
};

static const struct { uint16_t name; int8_t gen; } gen_kinds[MR_KINDS] = {
    [MR_K_GROUPS]  = { STR_MORSE_KIND_GROUPS, SBX_MORSE_GEN_GROUPS },
    [MR_K_KOCH]    = { STR_MORSE_KIND_KOCH, SBX_MORSE_GEN_KOCH },
    [MR_K_CALLS]   = { STR_MORSE_KIND_CALLS, SBX_MORSE_GEN_CALLS },
    [MR_K_WORDS]   = { STR_MORSE_KIND_WORDS, SBX_MORSE_GEN_WORDS },
    [MR_K_ABBREVS] = { STR_MORSE_KIND_ABBREVS, SBX_MORSE_GEN_ABBREVS },
    [MR_K_FILE]    = { STR_MORSE_KIND_FILE, SBX_MORSE_GEN_FILE },
};

static uint32_t seed_of(uint32_t now)
{
    return now * 2654435761u + 12345u;
}

static void note_id(int id)
{
    M.note_id = id;
    M.note[0] = 0;
}

static void note_text(const char *t)
{
    M.note_id = 0;
    format(M.note, sizeof M.note, "%s", t);
}

/* @t added to @buf (@cap bytes with its NUL), the oldest dropped to fit */
static void add_text(char *buf, int cap, const char *t)
{
    int n = (int)strlen(buf), k = (int)strlen(t);

    if (k >= cap) {
        t += k - (cap - 1);
        k = cap - 1;
    }
    if (n + k >= cap) {
        int drop = n + k - (cap - 1);

        memmove(buf, buf + drop, (unsigned)(n - drop) + 1);
        n -= drop;
    }
    memcpy(buf + n, t, (unsigned)k + 1);
}

int morse_run_ready(void)
{
    return work != 0;
}

/* no work area (the heap was full when the page opened): said, 1 */
static int no_work(void)
{
    if (work)
        return 0;
    note_id(STR_MORSE_NO_ROOM);
    return 1;
}

void morse_run_tone(int wpm)
{
    struct morse_tone t;

    if (!work)
        return;                         /* (no settings to take it from) */

    t.wpm = wpm > 0 ? wpm : sbx_morse_get(SBX_MORSE_WPM);
    t.char_wpm = sbx_morse_get(SBX_MORSE_CHAR_WPM);
    if (t.char_wpm && t.char_wpm < t.wpm)
        t.char_wpm = t.wpm;             /* (the echo's speed above the setting's) */
    t.weight = sbx_morse_get(SBX_MORSE_WEIGHT);
    t.extra_char = sbx_morse_get(SBX_MORSE_EXTRA_CHAR_GAP);
    t.extra_word = sbx_morse_get(SBX_MORSE_EXTRA_WORD_GAP);
    t.pitch = sbx_morse_get(SBX_MORSE_PITCH_HZ);
    t.volume = sbx_morse_get(SBX_MORSE_VOLUME);
    t.rise_ms = sbx_morse_get(SBX_MORSE_TONE_RISE_MS);
    morse_play_set(&t);
}

int morse_run_kind_name(int kind)
{
    return kind >= 0 && kind < MR_KINDS ? gen_kinds[kind].name : STR_NONE;
}

int morse_run_row_name(int row)
{
    return row >= 0 && row < MR_SET_ROWS ? row_names[row] : STR_NONE;
}

/* ------------------------------------------------------------ open, close */

static void settings_taken(void)
{
    sbx_morse_key_start();
    morse_run_tone(0);
}

void morse_run_open(uint32_t now)
{
    memset(&M, 0, sizeof M);
    M.file_i = -1;
    M.b_i = -1;
    mark_name[0] = 0;
    book_data = 0;
    M.e_last = -1;
    M.opened_at = now;
    poll_last = now;
    morse_play_open(1);                 /* (the paddle kept from the DSP's keyer either way) */
    work = page_mem_take(LIB_AT + sbx_morse_work_size(), "Morse trainer");
    if (work && sbx_morse_work_init((uint8_t *)work + LIB_AT, sbx_morse_work_size())) {
        vPortFree(work);
        work = 0;
    }
    if (no_work())
        return;                         /* nothing read, nothing to practise, nothing saved */
    settings_taken();                   /* the defaults until the card's are read */
    morse_card_load();
    note_id(STR_MORSE_SPEAKER_ONLY);
}

#define SAVE_ROOM (2 * MORSE_BLOB_MAX + MORSE_SCORES_MAX + 1)

static void save_all(void)
{
    /* the heap's for the moment: morse_card_save() copies them */
    uint8_t *b = heap_room(SAVE_ROOM) ? pvPortMalloc(SAVE_ROOM) : 0;
    uint8_t *set = b, *prog = b + MORSE_BLOB_MAX;
    char *scores = (char *)b + 2 * MORSE_BLOB_MAX;
    int sn, pn;

    if (!b) {
        note_id(STR_MORSE_NO_MEM);
        return;
    }
    sn = sbx_morse_settings_save(set, MORSE_BLOB_MAX);
    pn = sbx_morse_progress_save(prog, MORSE_BLOB_MAX);
    morse_scores_text(scores, MORSE_SCORES_MAX + 1);
    if (sn > 0 && pn > 0 && !morse_card_save(set, sn, prog, pn, scores))
        M.dirty = 0;
    vPortFree(b);
}

static void book_mark_set(void);

void morse_run_close(uint32_t now)
{
    morse_run_stop();
    book_mark_set();                    /* (written with the others below) */
    M.b_mark_due = 0;
    sbx_morse_add_minutes((int)((M.practice_ms + 30000) / 60000));
    M.practice_ms = 0;
    sbx_morse_file_release();
    morse_card_release();               /* the training file's memory back */
    if (M.loaded)                       /* (never the defaults over a card's file not yet read) */
        save_all();
    morse_play_open(0);
    if (work) {                         /* the trainer's memory back to the heap */
        sbx_morse_work_done();
        vPortFree(work);
        work = 0;
    }
    (void)now;
}

/* ------------------------------------------------------------ the card */

static void file_lent(void)
{
    int n, r;
    const uint8_t *d = morse_card_file(&n);
    char t[MR_NOTE];

    sbx_morse_file_release();
    M.file_items = 0;
    r = sbx_morse_file_lend(d, n);
    if (r > 0) {
        M.file_items = r;
        format(t, sizeof t, tr(STR_MORSE_FILE_ITEMS), M.file_name, r);
        note_text(t);
        return;
    }
    morse_card_release();               /* refused: its memory back */
    {
        static const uint16_t why[] = {
            STR_MORSE_FILE_BAD, STR_MORSE_FILE_TOO_BIG, STR_MORSE_FILE_EMPTY, STR_MORSE_FILE_TOO_MANY,
            STR_MORSE_FILE_LONG_LINE, STR_MORSE_FILE_NOT_TEXT, STR_MORSE_FILE_NO_MORSE, STR_MORSE_FILE_PROSIGN,
        };
        int k = -r < (int)(sizeof why / sizeof why[0]) ? -r : 0;

        format(t, sizeof t, tr(STR_MORSE_FILE_REFUSED), M.file_name, sbx_morse_file_error_line(), tr_id(why[k]));
        note_text(t);
    }
}

/* ------------------------------------------------------------ the book */

static void book_mark_set(void)
{
    char t[MORSE_MARK_MAX + 1];

    if (!M.b_name[0])
        return;
    format(t, sizeof t, "%s %u %d", M.b_name, (unsigned)M.b_start, M.b_chapter);
    if (!morse_card_mark_set(t)) {
        format(mark_name, sizeof mark_name, "%s", M.b_name);
        mark_off = M.b_start;
        mark_ch = M.b_chapter;
    }
}

/* a decimal number at *@p (moved past it): 0, or -1 none or too big */
static int number(const char **p, uint32_t *v)
{
    const char *s = *p;
    uint32_t n = 0;

    if (*s < '0' || *s > '9')
        return -1;
    for (; *s >= '0' && *s <= '9'; s++) {
        if (n > (0xFFFFFFFFu - 9) / 10)
            return -1;
        n = n * 10 + (uint32_t)(*s - '0');
    }
    *p = s;
    *v = n;
    return 0;
}

/* BOOK.MRK's "NAME OFFSET CHAPTER": the book and its place taken up (a
 * line of any other shape: none) */
static void book_mark_parse(const char *t)
{
    char name[9];
    uint32_t off, ch;
    int n = 0;

    while (t[n] && t[n] != ' ' && n < 8) {
        name[n] = t[n];
        n++;
    }
    name[n] = 0;
    t += n;
    if (*t++ != ' ' || !morse_name_ok(name) || number(&t, &off) || *t++ != ' ' || number(&t, &ch) || *t ||
        ch > 9999)
        return;
    format(mark_name, sizeof mark_name, "%s", name);
    mark_off = off;
    mark_ch = (int)ch;
    if (!M.b_name[0]) {                 /* the book last played, ready to go on */
        format(M.b_name, sizeof M.b_name, "%s", name);
        M.b_start = off;
        M.b_chapter = (int)ch;
    }
}

/* from byte @off, chapter @ch: the trainer told, the pieces read again */
static void book_seek(uint32_t off, int ch)
{
    morse_play_stop();
    sbx_morse_book_start(off, ch);
    M.b_start = off;
    M.b_chapter = ch;
    M.b_next = off;
    M.b_wait = M.b_eof = M.b_finished = 0;
    M.b_used = M.b_have = 0;
    M.b_sounding = M.b_pending = 0;
    M.b_end = 0;
    book_data = 0;
}

static void book_pick(const char *name)
{
    char t[MR_NOTE];

    format(M.b_name, sizeof M.b_name, "%s", name);
    M.b_hist_n = 0;
    M.b_text[0] = 0;
    M.b_end = 0;
    if (!strcmp(name, mark_name)) {     /* the book of BOOK.MRK: where it stopped */
        M.b_start = mark_off;
        M.b_chapter = mark_ch;
    } else {
        M.b_start = 0;
        M.b_chapter = 0;
    }
    format(t, sizeof t, tr(STR_MORSE_BOOK_AT), M.b_name, M.b_chapter);
    note_text(t);
}

/* the card's list for BOOK: the file after the one picked */
static void book_listed(void)
{
    int n = morse_card_count(), at = -1;

    if (!n) {
        note_id(STR_MORSE_NO_FILES);
        return;
    }
    for (int i = 0; i < n; i++)
        if (!strcmp(morse_card_name(i), M.b_name))
            at = i;
    M.b_i = (at + 1) % n;
    book_pick(morse_card_name(M.b_i));
}

void morse_run_book_next(void)
{
    if (no_work() || morse_card_state() == MORSE_C_BUSY)
        return;
    morse_run_stop();
    M.b_list_for_book = 1;
    morse_card_list();
    note_id(STR_MORSE_READING);
}

void morse_run_book_back(void)
{
    uint32_t off = M.b_start;
    int ch = M.b_chapter, k = M.b_hist_n;

    if (!M.b_name[0])
        return;
    if (k >= 2) {                       /* the sentence before the one playing (or paused at) */
        off = M.b_hist[k - 2];
        ch = M.b_hist_ch[k - 2];
        M.b_hist_n = k - 1;             /* (it, the newest kept: not kept twice as it plays) */
    } else if (k == 1) {                /* nothing before it kept: that one again */
        off = M.b_hist[0];
        ch = M.b_hist_ch[0];
    }
    book_seek(off, ch);
    M.b_text[0] = 0;
    M.b_mark_due = !M.running;
    {
        char t[MR_NOTE];

        format(t, sizeof t, tr(STR_MORSE_BOOK_AT), M.b_name, M.b_chapter);
        note_text(t);
    }
}

/* a sentence taken from the trainer: where it starts kept for BACK */
static void book_took(uint32_t start, int ch)
{
    if (!M.b_hist_n || M.b_hist[M.b_hist_n - 1] != start) {
        if (M.b_hist_n == MR_BOOK_HIST) {
            memmove(M.b_hist, M.b_hist + 1, sizeof M.b_hist - sizeof M.b_hist[0]);
            memmove(M.b_hist_ch, M.b_hist_ch + 1, sizeof M.b_hist_ch - sizeof M.b_hist_ch[0]);
            M.b_hist_n--;
        }
        M.b_hist[M.b_hist_n] = start;
        M.b_hist_ch[M.b_hist_n++] = ch;
    }
    M.b_start = start;
    M.b_chapter = ch;
}

static void book_poll(void)
{
    if (M.b_sounding) {
        if (morse_play_busy())
            return;
        M.b_sounding = 0;
        if (++M.b_played >= MR_BOOK_MARK_EVERY) {
            M.b_played = 0;
            M.b_mark_due = 1;
        }
    }
    if (M.b_pending) {
        if (morse_play_text(M.b_text))
            return;                     /* (the last text not taken yet) */
        M.b_pending = 0;
        M.b_sounding = 1;
        return;
    }
    for (int i = 0; i < 64; i++) {      /* (bounded: a piece is pushed in at most a few turns) */
        static char got[MR_BOOK_TEXT];  /* (the last one stays shown while none is ready) */
        uint64_t start = 0;
        int ch = 0, head = 0, n = sbx_morse_book_sentence(got, sizeof got, &start, &ch, &head);

        if (n > 0) {
            memcpy(M.b_text, got, sizeof M.b_text);
            book_took((uint32_t)start, ch);
            M.b_heading = head;
            M.b_pending = 1;
            if (!morse_play_text(M.b_text)) {
                M.b_pending = 0;
                M.b_sounding = 1;
            }
            return;
        }
        if (n < 0)
            break;
        if (book_data && M.b_used < M.b_have) {
            int k = sbx_morse_book_push(book_data + M.b_used, M.b_have - M.b_used);

            if (k < 0)
                break;
            M.b_used += k;
            continue;
        }
        if (M.b_eof) {
            if (!M.b_finished) {
                sbx_morse_book_finish();
                M.b_finished = 1;
                continue;
            }
            morse_run_stop();           /* the end: PLAY starts it again */
            M.b_end = 1;
            M.b_start = 0;
            M.b_chapter = 0;
            M.b_hist_n = 0;
            M.b_mark_due = 1;
            note_id(STR_MORSE_BOOK_END);
            return;
        }
        if (!M.b_wait && morse_card_state() == MORSE_C_IDLE) {
            M.b_asked = M.b_next;
            M.b_wait = 1;
            morse_card_chunk(M.b_name, M.b_next);
        }
        return;
    }
    morse_run_stop();                   /* (the trainer refused: never expected) */
    note_id(STR_MORSE_CARD_ERROR);
}

static void card_poll(void)
{
    int s = morse_card_state(), n;

    switch (s) {
    case MORSE_C_LOADED: {
        const uint8_t *b = morse_card_settings(&n);
        int r = n ? sbx_morse_settings_load(b, n) : 0;

        if (n && r == 2)
            note_id(STR_MORSE_SET_DAMAGED);
        b = morse_card_progress(&n);
        if (n)
            sbx_morse_progress_load(b, n);
        book_mark_parse(morse_card_mark());
        M.loaded = 1;
        morse_card_done();
        settings_taken();
        break;
    }
    case MORSE_C_LISTED:
        morse_card_done();
        if (M.b_list_for_book) {
            M.b_list_for_book = 0;
            book_listed();
            break;
        }
        if (!morse_card_count()) {
            note_id(STR_MORSE_NO_FILES);
            break;
        }
        M.file_i = (M.file_i + 1) % morse_card_count();
        format(M.file_name, sizeof M.file_name, "%s", morse_card_name(M.file_i));
        morse_card_read(M.file_name);
        break;
    case MORSE_C_READ:
        file_lent();
        morse_card_done();
        break;
    case MORSE_C_SAVED:
    case MORSE_C_MARKED:
        morse_card_done();
        break;
    case MORSE_C_CHUNK: {
        int eof;
        uint32_t off;
        const uint8_t *d = morse_card_chunk_data(&n, &eof, &off);

        if (M.b_wait && off == M.b_asked) {     /* (not a piece asked before a seek) */
            book_data = d;
            M.b_have = n;
            M.b_used = 0;
            M.b_next = off + (uint32_t)n;
            M.b_eof = eof;
            M.b_wait = 0;
        }
        morse_card_done();
        break;
    }
    case MORSE_C_TOOBIG:
        note_id(STR_MORSE_FILE_TOO_BIG_CARD);
        morse_card_done();
        break;
    case MORSE_C_NOFILE: case MORSE_C_EMPTY: case MORSE_C_NOCARD: case MORSE_C_NOMEM: case MORSE_C_ERROR:
        if (!M.loaded && s == MORSE_C_NOCARD)
            M.loaded = 1;               /* no card: the defaults, nothing to keep */
        note_id(s == MORSE_C_NOCARD ? STR_MORSE_NO_CARD : s == MORSE_C_NOMEM ? STR_MORSE_NO_MEM :
                s == MORSE_C_EMPTY ? STR_MORSE_FILE_EMPTY : STR_MORSE_CARD_ERROR);
        morse_card_done();
        M.b_list_for_book = 0;
        if (M.b_wait) {                 /* the book's piece not read: it stops */
            int id = M.note_id;

            M.b_wait = 0;
            morse_run_stop();
            note_id(id);
        }
        break;
    default:
        break;
    }
}

void morse_run_file_next(void)
{
    if (no_work() || morse_card_state() == MORSE_C_BUSY)
        return;
    morse_run_stop();
    morse_card_list();                  /* (listed again: the card may have changed) */
    note_id(STR_MORSE_READING);
}

/* ------------------------------------------------------------ views */

void morse_run_stop(void)
{
    if (M.view == MR_GAME && M.running)
        M.g_new_best = sbx_morse_record_scores();
    if (M.view == MR_BOOK && M.running) {       /* paused: PLAY goes on from this sentence */
        M.b_sounding = M.b_pending = 0;
        M.b_mark_due = 1;
        note_id(STR_MORSE_BOOK_PAUSED);
    }
    if (M.running)
        M.dirty = 1;
    M.running = 0;
    M.playing = 0;
    M.e_step = MR_E_IDLE;
    morse_play_stop();
    morse_run_tone(0);
}

void morse_run_view(int v)
{
    if (v < 0 || v >= MR_VIEWS || v == M.view)
        return;
    morse_run_stop();
    if (M.view == MR_SET && M.loaded)
        save_all();                         /* the settings kept once you leave them */
    M.view = v;
    M.keyed[0] = 0;
    note_id(v == MR_SET ? STR_MORSE_SET_HINT : STR_NONE);
}

void morse_run_kind_next(void)
{
    morse_run_stop();
    M.kind = (M.kind + 1) % MR_KINDS;
    if (M.kind == MR_K_FILE && !M.file_items)
        morse_run_file_next();
}

static int gen_kind(void)
{
    if (M.view == MR_KOCH)
        return SBX_MORSE_GEN_KOCH;
    if (M.kind == MR_K_FILE && !M.file_items)
        return SBX_MORSE_GEN_GROUPS;
    return gen_kinds[M.kind].gen;
}

void morse_run_start(uint32_t now)
{
    morse_run_stop();
    if (no_work())
        return;
    if (morse_play_refused()) {
        note_id(morse_play_refused());
        return;
    }
    M.shown[0] = 0;
    M.keyed[0] = 0;
    switch (M.view) {
    case MR_GEN:
    case MR_KOCH:
        if (M.view == MR_GEN && M.kind == MR_K_FILE && !M.file_items) {
            note_id(STR_MORSE_PICK_FILE);
            return;
        }
        sbx_morse_gen_start(gen_kind(), seed_of(now), 0);
        break;
    case MR_ECHO:
        sbx_morse_gen_start(gen_kind(), seed_of(now), 0);
        sbx_morse_echo_start();
        M.e_step = MR_E_SEND;
        M.e_right = M.e_asked = 0;
        M.e_last = -1;
        break;
    case MR_GAME:
        sbx_morse_game_start(seed_of(now));
        M.g_over = 0;
        M.g_new_best = 0;
        M.g_at = now;
        break;
    case MR_BOOK:
        if (!M.b_name[0]) {
            note_id(STR_MORSE_BOOK_PICK);
            return;
        }
        if (M.b_end) {
            M.b_start = 0;
            M.b_chapter = 0;
        }
        book_seek(M.b_start, M.b_chapter);
        break;
    default:
        return;
    }
    M.running = 1;
    note_id(STR_NONE);
}

/* ------------------------------------------------------------ settings */

static int set_stepped(int id, int dir)
{
    int lo, hi, step, zero_ok, v = sbx_morse_get(id), r = -2;

    if (v < 0 || sbx_morse_setting_range(id, &lo, &hi, &step, &zero_ok) < 0 || step <= 0)
        return -1;
    for (int tries = 0; tries < 64; tries++) {
        if (dir > 0)
            v = v == 0 && zero_ok && lo > 0 ? lo : v + step;
        else
            v = v == lo && zero_ok ? 0 : v - step;
        if (v > hi || (v < lo && !(v == 0 && zero_ok)))
            return r;
        r = sbx_morse_set(id, v);
        if (r != -3)                    /* a conflict with another setting: the next step may not */
            return r;
    }
    return r;
}

int morse_run_adjust(int row, int dir)
{
    int r;

    if (row < 0 || row >= MR_SET_ROWS || !dir || no_work())
        return -1;
    r = set_stepped(morse_run_set_ids[row], dir > 0 ? 1 : -1);
    if (!r) {
        M.dirty = 1;
        settings_taken();
    }
    return r;
}

void morse_run_koch(int dir)
{
    int v = sbx_morse_get(SBX_MORSE_KOCH_LESSON) + (dir > 0 ? 1 : -1);

    morse_run_stop();
    if (no_work())
        return;
    if (!sbx_morse_set(SBX_MORSE_KOCH_LESSON, v))
        M.dirty = 1;
}

void morse_run_value_text(int row, char *out, int cap)
{
    static const uint16_t keyers[] = {
        STR_MORSE_KEYER_IAMBIC_A, STR_MORSE_KEYER_IAMBIC_B, STR_MORSE_KEYER_ULTIMATIC,
        STR_MORSE_KEYER_NON_SQUEEZE, STR_MORSE_KEYER_STRAIGHT,
    };
    int id = row >= 0 && row < MR_SET_ROWS ? morse_run_set_ids[row] : -1, v = sbx_morse_get(id);

    if (cap <= 0)
        return;
    out[0] = 0;
    if (v < 0)
        return;
    switch (id) {
    case SBX_MORSE_KEYER_MODE:
        format(out, cap, "%s", v < (int)(sizeof keyers / sizeof keyers[0]) ? tr_id(keyers[v]) : "?");
        break;
    case SBX_MORSE_WPM:
        format(out, cap, "%d WPM", v);
        break;
    case SBX_MORSE_CHAR_WPM:
        if (v)
            format(out, cap, "%d WPM", v);
        else
            format(out, cap, "%s", tr(STR_MORSE_OFF));
        break;
    case SBX_MORSE_PITCH_HZ:
        format(out, cap, "%d Hz", v);
        break;
    case SBX_MORSE_ECHO_ADAPTIVE:
        format(out, cap, "%s", v ? tr(STR_MORSE_ON) : tr(STR_MORSE_OFF));
        break;
    case SBX_MORSE_ECHO_REPEATS:
        if (v >= 7)
            format(out, cap, "%s", tr(STR_MORSE_UNTIL_RIGHT));
        else
            format(out, cap, "%d", v);
        break;
    case SBX_MORSE_ECHO_STEP:
        format(out, cap, "+%d WPM", v);
        break;
    case SBX_MORSE_CHARSET:
        format(out, cap, "%s%s%s%s", v & 1 ? "A-Z " : "", v & 2 ? "0-9 " : "", v & 4 ? ".,? " : "",
               v & 8 ? "<AR>" : "");
        break;
    default:
        format(out, cap, "%d", v);
        break;
    }
}

/* ------------------------------------------------------------ the poll */

/* the contacts since the last poll through the trainer's keyer (1 ms
 * ticks), its tone to the speaker, what it decoded into the keyed text:
 * the new text into @got */
static void keys(uint32_t now, char *got, int cap)
{
    struct keys_mem *m = work;          /* (the poll runs only with it) */
    uint8_t *c = m->c, *tone = m->tone;
    static int was_on;                  /* the last poll's tone sounded */
    int n = morse_play_contacts(c, sizeof m->c), k = 0, any = 0, on = 0;

    for (int i = 0; i < n; i++) {
        int dit = c[i] & 1, dah = (c[i] >> 1) & 1;

        tone[k++] = (uint8_t)sbx_morse_key_tick(dit, dah);
        tone[k++] = (uint8_t)sbx_morse_key_tick(dit, dah);
        any |= c[i];
        on |= tone[k - 2] | tone[k - 1];
    }
    if (k && (on || was_on))            /* (silence after the tone once, then nothing: the line may close) */
        morse_play_tone(tone, k);
    was_on = on;
    any |= on;
    got[0] = 0;
    if (sbx_morse_key_read(got, cap) > 0) {
        add_text(M.keyed, sizeof M.keyed, got);
        M.key_at = now;
    } else if (any) {
        M.key_at = now;                 /* (keying: the answer not in yet) */
    }
}

static void gen_poll(void)
{
    if (M.playing) {
        if (morse_play_busy())
            return;
        add_text(M.shown, sizeof M.shown, M.item);      /* shown once it has played */
        add_text(M.shown, sizeof M.shown, " ");
        M.playing = 0;
    }
    if (sbx_morse_gen_next(M.item, sizeof M.item) <= 0) {
        morse_run_stop();
        note_id(STR_MORSE_DONE);
        return;
    }
    if (!morse_play_text(M.item))
        M.playing = 1;
}

/* @t trimmed of spaces into @out */
static void trimmed(char *out, int cap, const char *t)
{
    int a = 0, b = (int)strlen(t);

    while (t[a] == ' ')
        a++;
    while (b > a && t[b - 1] == ' ')
        b--;
    if (b - a >= cap)
        b = a + cap - 1;
    memcpy(out, t + a, (unsigned)(b - a));
    out[b - a] = 0;
}

static void echo_poll(uint32_t now)
{
    char ans[MR_KEYED + 1];

    switch (M.e_step) {
    case MR_E_SEND:
        if (morse_play_busy())
            return;
        if (sbx_morse_gen_next(M.item, sizeof M.item) <= 0) {
            morse_run_stop();
            note_id(STR_MORSE_DONE);
            return;
        }
        sbx_morse_echo_prompt(M.item);
        M.e_wpm = sbx_morse_echo_wpm();
        morse_run_tone(M.e_wpm);
        morse_play_text(M.item);
        M.e_asked++;
        M.e_step = MR_E_LISTEN;
        M.e_at = now;
        M.key_at = 0;
        M.keyed[0] = 0;
        break;
    case MR_E_LISTEN:
        if (morse_play_busy()) {        /* keyed over the prompt: not an answer */
            M.e_at = now;
            M.keyed[0] = 0;
            return;
        }
        if (!M.keyed[0] || M.keyed[strlen(M.keyed) - 1] != ' ') {     /* no word gap yet */
            if (!M.keyed[0] && now - M.e_at < MR_ECHO_SILENT_MS)
                return;                 /* (silent too long: an empty answer) */
            if (M.keyed[0]) {
                char g[MR_KEYED + 1];

                if (!M.key_at || now - M.key_at < MR_END_GAP_MS)
                    return;
                sbx_morse_key_flush();  /* keying stopped: the last character out */
                if (sbx_morse_key_read(g, sizeof g) > 0)
                    add_text(M.keyed, sizeof M.keyed, g);
            }
        }
        trimmed(ans, sizeof ans, M.keyed);
        M.e_last = sbx_morse_echo_answer(ans);
        if (M.e_last == 1)
            M.e_right++;
        M.dirty = 1;
        M.keyed[0] = 0;
        M.key_at = 0;
        if (M.e_last == 0) {            /* wrong: the same again */
            morse_play_text(M.item);
            M.e_at = now;
            return;
        }
        M.e_step = MR_E_PAUSE;
        M.e_at = now;
        break;
    case MR_E_PAUSE:
        if (now - M.e_at >= MR_ECHO_PAUSE_MS)
            M.e_step = MR_E_SEND;
        break;
    default:
        break;
    }
}

/* each character keyed (a prosign "<AR>" as one) to the game */
static void game_keys(const char *got)
{
    char one[8];

    for (const char *p = got; *p;) {
        int n = 1;

        if (*p == ' ') {
            p++;
            continue;
        }
        if (*p == '<') {
            const char *e = strchr(p, '>');

            n = e && e - p < (int)sizeof one - 1 ? (int)(e - p) + 1 : 1;
        }
        memcpy(one, p, (unsigned)n);
        one[n] = 0;
        sbx_morse_game_key(one);
        p += n;
    }
}

static void game_poll(uint32_t now, const char *got)
{
    int a, b, ev;
    char t[16], spawned[MORSE_PLAY_TEXT + 1];
    uint32_t ms = now - M.g_at;

    if (got[0])
        game_keys(got);
    while (ms > 0) {
        int step = ms > 1000 ? 1000 : (int)ms;

        sbx_morse_game_tick(step);
        ms -= (uint32_t)step;
    }
    M.g_at = now;
    spawned[0] = 0;
    while ((ev = sbx_morse_game_event(&a, &b)) != 0) {
        if (ev == SBX_MORSE_EV_SPAWN && sbx_morse_game_letter(a, t, sizeof t, 0, 0) == 1 &&
            strlen(spawned) + strlen(t) + 2 < sizeof spawned) {
            int n = (int)strlen(spawned);   /* each new letter played as it appears */

            format(spawned + n, (int)sizeof spawned - n, "%s%s", n ? " " : "", t);
        } else if (ev == SBX_MORSE_EV_OVER) {
            M.g_over = 1;
        }
    }
    if (spawned[0] && morse_play_text(spawned))
        morse_play_stats.texts_lost++;  /* (the last not yet taken: rare, the letter still falls) */
    sbx_morse_game_status(&M.g_score, &M.g_lives, &M.g_level);
    if (M.g_over) {
        M.g_new_best = sbx_morse_record_scores();
        M.running = 0;
        M.dirty = 1;
        note_id(M.g_new_best ? STR_MORSE_GAME_BEST : STR_MORSE_GAME_OVER);
    }
}

void morse_run_poll(uint32_t now)
{
    char got[MR_KEYED + 1];

    if (!work) {
        poll_last = now;
        return;                         /* nothing lent: nothing runs (the page says why) */
    }
    card_poll();
    keys(now, got, sizeof got);
    if (M.running) {
        M.practice_ms += now - poll_last;
        if (morse_play_refused()) {
            morse_run_stop();
            note_id(morse_play_refused());
        }
    }
    poll_last = now;
    if (M.b_mark_due && morse_card_state() == MORSE_C_IDLE) {    /* where the book is, to the card */
        M.b_mark_due = 0;
        book_mark_set();
        morse_card_mark_save();
    }
    if (!M.running)
        return;
    switch (M.view) {
    case MR_GEN:
    case MR_KOCH:
        gen_poll();
        break;
    case MR_ECHO:
        echo_poll(now);
        break;
    case MR_GAME:
        game_poll(now, got);
        break;
    case MR_BOOK:
        book_poll();
        break;
    default:
        break;
    }
}

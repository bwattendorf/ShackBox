/* MENU > DIGITAL > MORSE's files on the card: see morse_card.h */
#undef LOG_TAG
#define LOG_TAG "morse"
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "morse_card.h"
#include "remote.h"
#include "sd_paths.h"
#include "shackbox_morse.h"

#define DATE  0x5D93                    /* 2026-12-19: no clock here (as theme_card.c's) */
#define BARRIER() __asm__ volatile("" ::: "memory")

_Static_assert(MORSE_FILE_MAX % 512 == 0, "fat_load reads whole sectors");
_Static_assert(MORSE_BLOB_MAX % 512 == 0, "fat_load reads whole sectors");

enum { JOB_NONE, JOB_LOAD, JOB_SAVE, JOB_LIST, JOB_READ, JOB_CHUNK, JOB_MARK };

static volatile int state = MORSE_C_IDLE;
static volatile int asked = JOB_NONE;
static char job_name[MORSE_NAME_MAX + 1];

/* the settings and progress files, JOB_LOAD's or JOB_SAVE's: the heap's
 * only while a job has them (MORSE_BLOB_MAX each, then the scores' text
 * for JOB_SAVE), given back after the save or once the GUI took the load */
static uint8_t *blobs;
#define set_b (blobs)
#define prog_b (blobs + MORSE_BLOB_MAX)
#define scores_text ((char *)blobs + 2 * MORSE_BLOB_MAX)
static int set_n, prog_n;
static int scores_n;

static void blobs_free(void)
{
    vPortFree(blobs);
    blobs = 0;
    set_n = prog_n = scores_n = 0;
}

static char names[MORSE_NAMES][MORSE_NAME_MAX + 1];
static int n_names;

static uint8_t *file_b;                 /* JOB_READ: the heap's, until released */
static int file_n;

/* the book: a sector read (JOB_CHUNK), BOOK.MRK read at the load into it
 * too (no book is playing then); the mark to write, the GUI's, copied
 * for the job when it is asked */
static uint8_t chunk_b[MORSE_CHUNK] __attribute__((aligned(4)));
static uint32_t chunk_off;              /* asked */
static int chunk_at, chunk_n, chunk_eof;    /* the bytes asked: chunk_b[chunk_at..] */
static char mark_gui[MORSE_MARK_MAX + 1];   /* the GUI task's */
static char mark_job[MORSE_MARK_MAX + 1];   /* the job's copy */
static char mark_read[MORSE_MARK_MAX + 1];  /* JOB_LOAD's */

/* ------------------------------------------------------------ the GUI task */

static void ask(int what, const char *name)
{
    if (name)
        format(job_name, sizeof job_name, "%s", name);
    asked = what;
    BARRIER();
    state = MORSE_C_BUSY;
}

void morse_card_load(void)
{
    if (state != MORSE_C_BUSY)
        ask(JOB_LOAD, 0);
}

int morse_card_save(const uint8_t *set, int sn, const uint8_t *prog, int pn, const char *scores)
{
    int n = scores ? (int)strlen(scores) : 0;

    if (state == MORSE_C_BUSY || sn < 0 || pn < 0 || sn > MORSE_BLOB_MAX || pn > MORSE_BLOB_MAX ||
        n > MORSE_SCORES_MAX)
        return -1;
    if (blobs)                          /* (a load the GUI never took) */
        blobs_free();
    if (!heap_room(2 * MORSE_BLOB_MAX + (unsigned)n + 1) ||
        !(blobs = pvPortMalloc(2 * MORSE_BLOB_MAX + (unsigned)n + 1))) {
        blobs = 0;
        state = MORSE_C_NOMEM;
        return -1;
    }
    memcpy(scores_text, scores ? scores : "", (unsigned)n + 1);
    scores_n = n;
    memcpy(set_b, set, (unsigned)sn);
    memcpy(prog_b, prog, (unsigned)pn);
    set_n = sn;
    prog_n = pn;
    memcpy(mark_job, mark_gui, sizeof mark_job);
    ask(JOB_SAVE, 0);
    return 0;
}

void morse_card_list(void)
{
    if (state != MORSE_C_BUSY)
        ask(JOB_LIST, 0);
}

void morse_card_read(const char *name)
{
    if (state == MORSE_C_BUSY || !morse_name_ok(name))
        return;
    morse_card_release();
    ask(JOB_READ, name);
}

int morse_card_state(void)
{
    int s = state;

    BARRIER();
    return s;
}

const uint8_t *morse_card_settings(int *n)
{
    *n = state == MORSE_C_LOADED && blobs ? set_n : 0;
    return blobs ? set_b : (const uint8_t *)"";
}

const uint8_t *morse_card_progress(int *n)
{
    *n = state == MORSE_C_LOADED && blobs ? prog_n : 0;
    return blobs ? prog_b : (const uint8_t *)"";
}

int morse_card_count(void)
{
    return state != MORSE_C_BUSY ? n_names : 0;
}

const char *morse_card_name(int i)
{
    return state != MORSE_C_BUSY && i >= 0 && i < n_names ? names[i] : "";
}

const uint8_t *morse_card_file(int *n)
{
    *n = state != MORSE_C_BUSY && file_b ? file_n : 0;
    return file_b;
}

void morse_card_chunk(const char *name, uint32_t offset)
{
    if (state == MORSE_C_BUSY || !morse_name_ok(name))
        return;
    chunk_off = offset;
    ask(JOB_CHUNK, name);
}

const uint8_t *morse_card_chunk_data(int *n, int *eof, uint32_t *offset)
{
    int ok = state == MORSE_C_CHUNK;

    *n = ok ? chunk_n : 0;
    *eof = ok ? chunk_eof : 0;
    *offset = chunk_off;
    return chunk_b + (ok ? chunk_at : 0);
}

int morse_card_mark_set(const char *text)
{
    if (state == MORSE_C_BUSY || (int)strlen(text) > MORSE_MARK_MAX)
        return -1;
    format(mark_gui, sizeof mark_gui, "%s", text);
    return 0;
}

int morse_card_mark_save(void)
{
    if (state == MORSE_C_BUSY || !mark_gui[0])
        return -1;
    if (blobs)                          /* (a load the GUI never took) */
        blobs_free();
    memcpy(mark_job, mark_gui, sizeof mark_job);
    ask(JOB_MARK, 0);
    return 0;
}

const char *morse_card_mark(void)
{
    return state == MORSE_C_LOADED ? mark_read : "";
}

void morse_card_release(void)
{
    if (state == MORSE_C_BUSY || !file_b)
        return;
    vPortFree(file_b);
    file_b = 0;
    file_n = 0;
}

void morse_card_done(void)
{
    if (state != MORSE_C_BUSY) {
        if (blobs)                      /* the load taken: its memory back */
            blobs_free();
        state = MORSE_C_IDLE;
    }
}

/* one line into @out at @n (whole, or not at all): the new length */
static int add_line(char *out, int cap, int n, const char *t)
{
    int k = (int)strlen(t);

    if (n + k + 1 > cap)
        return n;
    memcpy(out + n, t, (unsigned)k + 1);
    return n + k;
}

int morse_scores_text(char *out, int cap)
{
    static const struct { int slot; const char *name; } best[] = {
        { SBX_MORSE_BEST_FALLING, "Falling letters, best score" },
        { SBX_MORSE_BEST_ECHO, "Echo, best speed (WPM)" },
        { SBX_MORSE_BEST_COPY, "Copy, most characters right in a row" },
        { SBX_MORSE_BEST_CHAIN, "Memory chain, best" },
        { SBX_MORSE_BEST_PILEUP, "Pileup, best" },
        { SBX_MORSE_BEST_QSO, "QSO practice, best" },
    };
    char t[80], c[12];
    int n = 0, tries, misses;

    if (cap <= 0)
        return 0;
    out[0] = 0;
    n = add_line(out, cap, n, "ShackBox Morse trainer: scores and progress (written by the radio)\r\n");
    format(t, sizeof t, "Koch lesson %d, level reached %d\r\n", sbx_morse_get(SBX_MORSE_KOCH_LESSON),
           sbx_morse_koch_level());
    n = add_line(out, cap, n, t);
    for (unsigned i = 0; i < sizeof best / sizeof best[0]; i++) {
        format(t, sizeof t, "%s: %d\r\n", best[i].name, sbx_morse_best(best[i].slot));
        n = add_line(out, cap, n, t);
    }
    n = add_line(out, cap, n, "Character: tries, misses\r\n");
    for (int i = 0; i < sbx_morse_chars(); i++) {
        if (sbx_morse_char_stats(i, &tries, &misses) < 0 || tries <= 0)
            continue;
        if (sbx_morse_char(i, c, sizeof c) < 0)
            continue;
        format(t, sizeof t, "%s: %d, %d\r\n", c, tries, misses);
        n = add_line(out, cap, n, t);
    }
    return n;
}

/* ------------------------------------------------------------ the remote task */

static void listed(const char *name, uint32_t size, int is_dir, void *arg)
{
    char base[MORSE_NAME_MAX + 1];
    int n = 0;

    (void)arg;
    if (is_dir || !size || n_names >= MORSE_NAMES)
        return;
    while (name[n] && name[n] != '.' && n < MORSE_NAME_MAX) {
        base[n] = name[n];
        n++;
    }
    base[n] = 0;
    if (name[n] != '.' || strcmp(name + n + 1, SDP_MORSE_EXT) || !morse_name_ok(base))
        return;
    for (int i = 0; i < n_names; i++)
        if (!strcmp(names[i], base))
            return;                     /* in the new folder and the old */
    memcpy(names[n_names++], base, (unsigned)n + 1);
}

static int card_ok(void)
{
    return ic705_dir || !card_open();
}

static int list(void)
{
    n_names = 0;
    if (!card_ok())
        return MORSE_C_NOCARD;
    return sdp_each(SDP_MORSE, listed, 0) == E_NOCARD ? MORSE_C_NOCARD : MORSE_C_LISTED;
}

/* @name (MORSE_BLOB_MAX at most) into @b: its size, 0 missing, too big or unread */
static int blob(const char *name, uint8_t *b)
{
    uint32_t dir, cluster, size;
    int r;

    if (sdp_find(SDP_MORSE, name, &dir, &cluster, &size) || !size || size > MORSE_BLOB_MAX)
        return 0;
    if ((r = fat_load(cluster, size, b, MORSE_BLOB_MAX))) {
        LOGW("%s: %s", name, error_name(r));
        return 0;
    }
    return (int)size;
}

/* BOOK.MRK into mark_read: one line of printable text, "" if missing or not that */
static void mark_load(void)
{
    uint32_t dir, cluster, size;
    int r;

    mark_read[0] = 0;
    if (sdp_find(SDP_MORSE, SDP_MORSE_MARK, &dir, &cluster, &size) || !size || size > MORSE_MARK_MAX)
        return;
    if ((r = fat_load(cluster, size, chunk_b, sizeof chunk_b))) {
        LOGW("%s: %s", SDP_MORSE_MARK, error_name(r));
        return;
    }
    for (uint32_t i = 0; i < size; i++) {
        char c = (char)chunk_b[i];

        if (c == '\r' || c == '\n') {
            size = i;
            break;
        }
        if (c < ' ' || c > '~')
            return;                     /* not a mark of ours */
    }
    memcpy(mark_read, chunk_b, size);
    mark_read[size] = 0;
}

static int load(void)
{
    set_n = prog_n = 0;
    if (!card_ok())
        return MORSE_C_NOCARD;
    if (blobs)
        blobs_free();
    if (!heap_room(2 * MORSE_BLOB_MAX) || !(blobs = pvPortMalloc(2 * MORSE_BLOB_MAX)))
        return blobs = 0, MORSE_C_NOMEM;
    set_n = blob(SDP_MORSE_SET, set_b);
    prog_n = blob(SDP_MORSE_PROG, prog_b);
    mark_load();
    return MORSE_C_LOADED;
}

/* @data written as @name: MORSE.TMP first, then renamed, so a power cut
 * leaves the old file or the new one */
static int put(uint32_t dir, const char *name, const uint8_t *data, int n)
{
    int r = fat_done(fat_write(dir, SDP_MORSE_TMP, data, (uint32_t)n, DATE, 0));

    if (!r) {
        r = fat_delete(dir, name);
        if (r == E_NOFILE)
            r = 0;
        r = r ? r : fat_done(fat_rename(dir, SDP_MORSE_TMP, name));
    }
    if (r)
        LOGW("%s: %s", name, error_name(r));
    return r;
}

static int write_mark(uint32_t dir)
{
    char t[MORSE_MARK_MAX + 3];
    int n = format(t, sizeof t, "%s\r\n", mark_job);

    return put(dir, SDP_MORSE_MARK, (const uint8_t *)t, n);
}

static int write_files(void)
{
    uint32_t dir;
    int r;

    if (!card_ok())
        return MORSE_C_NOCARD;
    if ((r = sdp_write_dir(SDP_MORSE, DATE, 0, &dir)))
        return r == E_NOCARD ? MORSE_C_NOCARD : MORSE_C_ERROR;
    if ((set_n && put(dir, SDP_MORSE_SET, set_b, set_n)) || (prog_n && put(dir, SDP_MORSE_PROG, prog_b, prog_n)) ||
        put(dir, SDP_MORSE_SCORE, (const uint8_t *)scores_text, scores_n))
        return MORSE_C_ERROR;
    if (mark_job[0] && write_mark(dir))
        return MORSE_C_ERROR;
    return MORSE_C_SAVED;
}

static int mark_only(void)
{
    uint32_t dir;
    int r;

    if (!card_ok())
        return MORSE_C_NOCARD;
    if ((r = sdp_write_dir(SDP_MORSE, DATE, 0, &dir)))
        return r == E_NOCARD ? MORSE_C_NOCARD : MORSE_C_ERROR;
    return write_mark(dir) ? MORSE_C_ERROR : MORSE_C_MARKED;
}

/* a book's piece: the sector holding chunk_off, from chunk_off to the
 * sector's (or the file's) end */
static int read_chunk(const char *name)
{
    char f[13];
    struct fat_reader rd;
    uint32_t dir, cluster, size, sector = chunk_off & ~511u, n;
    int r;

    chunk_n = chunk_at = chunk_eof = 0;
    if (!card_ok())
        return MORSE_C_NOCARD;
    format(f, sizeof f, "%s.%s", name, SDP_MORSE_EXT);
    if ((r = sdp_find(SDP_MORSE, f, &dir, &cluster, &size)))
        return r == E_NOCARD ? MORSE_C_NOCARD : r == E_NOFILE ? MORSE_C_NOFILE : MORSE_C_ERROR;
    if (!size)
        return MORSE_C_EMPTY;
    if (chunk_off >= size) {            /* (the end already: nothing more) */
        chunk_eof = 1;
        return MORSE_C_CHUNK;
    }
    n = size - sector < MORSE_CHUNK ? size - sector : MORSE_CHUNK;
    fat_reader_open(&rd, cluster, size);
    if ((r = fat_read_at(&rd, sector, chunk_b, n))) {
        LOGW("%s: %s", f, error_name(r));
        return MORSE_C_ERROR;
    }
    chunk_at = (int)(chunk_off - sector);
    chunk_n = (int)n - chunk_at;
    chunk_eof = sector + n >= size;
    return MORSE_C_CHUNK;
}

static int read_file(const char *name)
{
    char f[13];
    uint32_t dir, cluster, size, room;
    int r;

    if (!card_ok())
        return MORSE_C_NOCARD;
    format(f, sizeof f, "%s.%s", name, SDP_MORSE_EXT);
    if ((r = sdp_find(SDP_MORSE, f, &dir, &cluster, &size)))
        return r == E_NOCARD ? MORSE_C_NOCARD : r == E_NOFILE ? MORSE_C_NOFILE : MORSE_C_ERROR;
    if (!size)
        return MORSE_C_EMPTY;
    if (size > MORSE_FILE_MAX) {
        LOGW("%s: %u bytes, more than %d: not read", f, (unsigned)size, MORSE_FILE_MAX);
        return MORSE_C_TOOBIG;
    }
    room = (size + 511) / 512 * 512;
    if (!heap_room(room) || !(file_b = pvPortMalloc(room)))
        return file_b = 0, MORSE_C_NOMEM;
    if ((r = fat_load(cluster, size, file_b, room))) {
        vPortFree(file_b);
        file_b = 0;
        LOGW("%s: %s", f, error_name(r));
        return MORSE_C_ERROR;
    }
    file_n = (int)size;
    return MORSE_C_READ;
}

void morse_card_poll(void)
{
    int s;

    if (state != MORSE_C_BUSY)
        return;
    switch (asked) {
    case JOB_LOAD: s = load(); break;
    case JOB_SAVE:
        s = write_files();
        blobs_free();
        break;
    case JOB_LIST: s = list(); break;
    case JOB_READ: s = read_file(job_name); break;
    case JOB_CHUNK: s = read_chunk(job_name); break;
    case JOB_MARK: s = mark_only(); break;
    default: s = MORSE_C_IDLE; break;
    }
    asked = JOB_NONE;
    BARRIER();
    state = s;
}

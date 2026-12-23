/* Instant replay: see replay.h */
#undef LOG_TAG
#define LOG_TAG "replay"
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "lang.h"
#include "lib.h"
#include "log.h"
#include "page_mem.h"
#include "play_tx.h"
#include "radio.h"
#include "rec.h"
#include "replay.h"
#include "replay_buf.h"

#define CHUNK      (REPLAY_RATE / 100)  /* 10 ms at 8 kHz: what a poll feeds at a time */
#define AHEAD_MS   40                   /* the sound kept this far ahead of the DSP */
#define FEED_MAX   8                    /* chunks a poll at most (play_ahead_ms may not move) */
#define DRAIN_MS   200                  /* after the last chunk: at most this until it has played */

static const uint8_t lengths[] = REPLAY_LENGTHS;

/* What the heap gives, while ON: the ring's control and buffers, then its
 * blocks and their numbers (replay_ring_bytes). One block, so it goes
 * back whole. */
struct store {
    struct replay_ring ring;
    int16_t block[REPLAY_BLOCK_SAMPLES];        /* the block being played, decoded */
    int16_t save[REPLAY_BLOCK_SAMPLES];         /* the block being saved (the remote task's) */
    int16_t s48[CHUNK * REPLAY_UP];             /* a chunk at 48 kHz */
    struct replay_up up;
};

/* the radio task's own */
static struct store *store;             /* 0: OFF, or refused */
static int have_setting;                /* the setting the store is for (or was refused for) */
static struct {
    uint32_t next, last;                /* the next block to play, the last */
    int at;                             /* the next sample in store->block; REPLAY_BLOCK_SAMPLES: none */
    uint32_t fed;                       /* 8 kHz samples sent */
    uint32_t total;
    int draining;                       /* all sent: waiting for it to be heard */
    uint32_t drain_polls;
} pl;

/* asked from any task; the radio task acts (replay_poll) */
static volatile int want_play, want_stop;

/* shared: under a critical section */
static struct replay_status rs;
static volatile int readers;            /* a save reading the store: not given back meanwhile */

/* the save's place: the remote task's (rec.c calls take and done) */
static struct {
    uint32_t next, last;
    int at;                             /* in store->save; REPLAY_BLOCK_SAMPLES: none */
} sv;

static void rnote(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void rnote(const char *fmt, ...)
{
    char t[sizeof rs.note];
    va_list ap;

    va_start(ap, fmt);
    vformat(t, sizeof t, fmt, ap);
    va_end(ap);
    LOGI("%s", t);
    taskENTER_CRITICAL();
    memcpy(rs.note, t, sizeof t);
    rs.note_seq++;
    taskEXIT_CRITICAL();
}

/* ------------------------------------------------------------ the setting */

int replay_seconds_of(int setting)
{
    for (unsigned i = 0; i < sizeof lengths; i++)
        if (setting == lengths[i])
            return setting;
    return 0;
}

int replay_next_setting(int setting)
{
    int s = replay_seconds_of(setting);

    if (!s)
        return lengths[0];
    for (unsigned i = 0; i + 1 < sizeof lengths; i++)
        if (s == lengths[i])
            return lengths[i + 1];
    return 0;                           /* the longest: OFF */
}

void replay_setting_text(int setting, char *t, int size)
{
    int s = replay_seconds_of(setting), refused;

    taskENTER_CRITICAL();
    refused = rs.refused;
    taskEXIT_CRITICAL();
    if (!s)
        format(t, size, "%s", tr(STR_REPLAY_OFF));
    else if (refused == s)
        format(t, size, tr(STR_REPLAY_S_NO_ROOM), s);
    else
        format(t, size, tr(STR_REPLAY_S), s);
}

/* ------------------------------------------------------------ the store */

void replay_sample(int16_t s)
{
    if (store)
        replay_ring_put(&store->ring, s);
}

/* the store given back, unless a save reads it: 0, or -1 (later, then) */
static int give_back(void)
{
    struct store *was;

    taskENTER_CRITICAL();
    was = readers ? 0 : store;
    if (was) {
        store = 0;                      /* replay_save sees it gone from now */
        rs.seconds = 0;
        rs.bytes = 0;
        rs.heard_ms = 0;
    }
    taskEXIT_CRITICAL();
    if (!was)
        return store ? -1 : 0;
    radio_audio_use(RADIO_AUDIO_REPLAY, 0);
    vPortFree(was);
    LOGI("the store given back");
    return 0;
}

/* the store for @seconds from the heap (0: none) */
static void take_store(int seconds)
{
    uint32_t bytes;
    void *p;

    taskENTER_CRITICAL();
    rs.refused = 0;
    taskEXIT_CRITICAL();
    if (!seconds)
        return;
    bytes = (uint32_t)sizeof(struct store) + replay_ring_bytes((uint32_t)seconds);
    p = page_mem_take(bytes, "instant replay");
    if (!p) {                           /* a note, nothing kept; asked again when the setting changes */
        taskENTER_CRITICAL();
        rs.refused = seconds;
        taskEXIT_CRITICAL();
        rnote("Replay: no room for %d s (%u KB)", seconds, (unsigned)(bytes / 1024));
        return;
    }
    store = p;
    memset(store, 0, sizeof *store);
    replay_ring_init(&store->ring, (uint8_t *)p + sizeof *store, (uint32_t)seconds);
    taskENTER_CRITICAL();
    rs.seconds = seconds;
    rs.bytes = bytes;
    taskEXIT_CRITICAL();
    radio_audio_use(RADIO_AUDIO_REPLAY, 1);
    rnote("Replay: the last %d s kept (%u KB)", seconds, (unsigned)(bytes / 1024));
}

/* ------------------------------------------------------------ playing */

static void play_end(const char *why)
{
    radio_replay_audio(0);              /* the receive audio again, at once */
    taskENTER_CRITICAL();
    rs.state = REPLAY_IDLE;
    rs.play_ms = 0;
    rs.play_total_ms = 0;
    taskEXIT_CRITICAL();
    want_play = 0;
    if (why)
        rnote("Replay: %s", why);
}

/* why the replay may not play now, 0 if it may */
static const char *refusal(void)
{
    if (!store)
        return "OFF: SET > Function";
    if (radio_tx.on)
        return "not while transmitting";
    /* FreeDV too (#107): its speech uses the same SHARC play ring */
    if (RADIO_MODE_DV(radio.mode) || RADIO_MODE_FDV(radio.mode))
        return "not in a DV mode";
    return 0;
}

static void play_begin(void)
{
    const char *why = refusal();

    want_play = 0;
    if (why) {
        rnote("Replay: %s", why);
        return;
    }
    if (!replay_ring_snap(&store->ring, &pl.next, &pl.last)) {
        rnote("Replay: nothing heard yet");
        return;
    }
    pl.at = REPLAY_BLOCK_SAMPLES;
    pl.fed = 0;
    pl.total = (pl.last - pl.next + 1) * REPLAY_BLOCK_SAMPLES;
    pl.draining = 0;
    pl.drain_polls = 0;
    memset(&store->up, 0, sizeof store->up);
    play_audio_start();                 /* the sound line, from silence */
    radio_replay_audio(1);              /* the DSP plays it in place of the receive audio */
    taskENTER_CRITICAL();
    rs.state = REPLAY_PLAYING;
    rs.play_ms = 0;
    rs.play_total_ms = pl.total / (REPLAY_RATE / 1000);
    taskEXIT_CRITICAL();
    rnote("Replay: playing %u s; EXIT stops", (unsigned)((pl.total + REPLAY_RATE / 2) / REPLAY_RATE));
}

/* the next CHUNK samples into @out: how many (fewer at the end, or where
 * a block is gone) */
static int next_chunk(int16_t *out)
{
    int n = 0;

    while (n < CHUNK) {
        if (pl.at >= REPLAY_BLOCK_SAMPLES) {
            if (pl.next > pl.last || replay_ring_read(&store->ring, pl.next, store->block)) {
                pl.next = pl.last + 1;  /* the end (or overtaken: not expected, see replay_buf.h) */
                break;
            }
            pl.next++;
            pl.at = 0;
        }
        out[n++] = store->block[pl.at++];
    }
    return n;
}

static void play_feed(void)
{
    int16_t in[CHUNK];

    if (pl.draining) {                  /* sent: heard once the DSP has played it */
        if (play_ahead_ms() <= 0 || ++pl.drain_polls * 10 >= DRAIN_MS)
            play_end("played");
        return;
    }
    for (int k = 0; k < FEED_MAX && play_ahead_ms() < AHEAD_MS; k++) {
        int n = next_chunk(in);

        if (n < CHUNK)
            memset(in + n, 0, (size_t)(CHUNK - n) * sizeof in[0]);
        replay_up6(&store->up, in, CHUNK, store->s48);
        if (play_audio_put(store->s48, CHUNK * REPLAY_UP) <= 0) {
            play_end("no sound line to the DSP");
            return;
        }
        pl.fed += (uint32_t)n;
        taskENTER_CRITICAL();
        rs.play_ms = pl.fed / (REPLAY_RATE / 1000);
        taskEXIT_CRITICAL();
        if (n < CHUNK) {
            pl.draining = 1;
            return;
        }
    }
}

/* ------------------------------------------------------------ the poll */

void replay_poll(int setting)
{
    int playing = rs.state == REPLAY_PLAYING;

    if (setting != have_setting) {
        if (playing)
            play_end("stopped: setting changed");
        playing = 0;
        if (!give_back()) {             /* else a save reads it: the next poll */
            have_setting = setting;
            take_store(replay_seconds_of(setting));
        }
    }
    if (playing) {
        const char *why = want_stop ? "stopped" : refusal();

        if (why)
            play_end(why);
        else
            play_feed();
    } else if (want_play && !want_stop) {
        play_begin();
    }
    want_stop = 0;
    if (store) {
        uint32_t first, last, n = replay_ring_snap(&store->ring, &first, &last);

        taskENTER_CRITICAL();
        rs.heard_ms = n * REPLAY_BLOCK_SAMPLES / (REPLAY_RATE / 1000);
        taskEXIT_CRITICAL();
    }
}

int replay_play(void)
{
    const char *why = refusal();

    if (why) {
        rnote("Replay: %s", why);
        return -1;
    }
    want_stop = 0;
    want_play = 1;
    return 0;
}

void replay_stop(void)
{
    want_play = 0;
    want_stop = 1;
}

int replay_playing(void)
{
    return want_play || rs.state == REPLAY_PLAYING;
}

/* ------------------------------------------------------------ saving */

static uint32_t save_take(void *ctx, int16_t *out, uint32_t max)
{
    uint32_t n = 0;

    while (n < max) {
        if (sv.at >= REPLAY_BLOCK_SAMPLES) {
            if (sv.next > sv.last || replay_ring_read(&store->ring, sv.next, store->save))
                break;
            sv.next++;
            sv.at = 0;
        }
        out[n++] = store->save[sv.at++];
    }
    return n;
}

static void save_ended(void *ctx, int error, const char *name, uint32_t bytes)
{
    taskENTER_CRITICAL();
    readers = 0;
    rs.saving = 0;
    taskEXIT_CRITICAL();
    if (error)
        rnote("Replay: not saved (%s)", error_name(error));
    else
        rnote("Replay: saved %s, %u s", name, (unsigned)(bytes / 2 / REPLAY_RATE));
}

static const struct rec_source source = { REPLAY_RATE, save_take, save_ended, 0 };

int replay_save(void)
{
    const char *why = 0;

    taskENTER_CRITICAL();
    if (!store)
        why = "OFF: SET > Function";
    else if (rs.saving)
        why = "already saving";
    else if (!replay_ring_snap(&store->ring, &sv.next, &sv.last))
        why = "nothing heard yet";
    else {
        sv.at = REPLAY_BLOCK_SAMPLES;
        readers = 1;                    /* the store kept until done */
        rs.saving = 1;
    }
    taskEXIT_CRITICAL();
    if (why) {
        rnote("Replay: %s", why);
        return -1;
    }
    rnote("Replay: saving to the card");
    rec_save(&source);
    return 0;
}

void replay_status(struct replay_status *out)
{
    taskENTER_CRITICAL();
    *out = rs;
    if (want_play)
        out->state = REPLAY_PLAYING;    /* asked: the next poll starts it */
    taskEXIT_CRITICAL();
}

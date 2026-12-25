/* CUBESAT.BIN's receiver glue: see cubesat_rx.h. Receive only. */
#include "FreeRTOS.h"
#include "task.h"
#include "cubesat_rx.h"
#include "errors.h"
#include "fat.h"
#include "gps.h"
#include "kit_radio.h"
#include "app_kit.h"
#include "lib.h"
#include "log.h"
#include "recfile.h"
#include "remote.h"
#include "sd_paths.h"

#undef LOG_TAG
#define LOG_TAG "cubesat"

#define RING_N   16384                  /* ~1 s of the 16 kHz feed: the task decodes in real time */
#define BLK      512                    /* samples pushed to the decoder at a time */
#define POLL_MS  20
#define RATE     16000                  /* the feed's rate; crates/bpsk1200 takes it directly */
#define STACK    2048                   /* words, 8 kB: the decoder keeps its state in the library */
#define QUEUE    2048                   /* record bytes waiting for the card */
#define CFG_MAX  256
#define DATE     0x5D91                 /* a record's file date without the GPS's (2026-12-17) */

#define CUBE_CFG_FILE "CUBESAT.TXT"     /* \SHACKBOX\CONFIG */
#define CUBE_LOG_FILE "CUBESAT.TXT"     /* \SHACKBOX\LOGS (a different folder) */
#define CUBE_LOG_OLD  "CUBESAT.OLD"

static int16_t ring[RING_N];
static volatile uint32_t ring_w;
static TaskHandle_t task;

/* shared, under the critical section */
static struct cube_cfg cfg = { CUBE_CENTRE_DEF, 1, CUBE_LOOP_DEF, 1 };
static volatile uint32_t cfg_gen = 1;   /* bumped when centre/scramble/loopbw change */
static volatile int cfg_dirty;          /* the operator changed a setting: save it */
static struct cube_frames frames;
static char tuned[CUBE_NAME];
static struct cubesat_status st = { .centre_hz = CUBE_CENTRE_DEF, .scrambled = 1, .loop_bw = CUBE_LOOP_DEF, .save = 1 };

/* the satellite list the remote task read */
static struct cube_sat_list sats;
static char sats_buf[SDP_SAT_SATS_MAX]; /* SATS.TXT bytes (the remote task's) */

/* the card's record queue (the task fills it, the remote task drains) */
static char queue[QUEUE];
static int queued, queued_recs;
static char wbuf[QUEUE];
static char rec[CUBE_TNC2_MAX + 48];

void cubesat_rx_sample(int16_t s)
{
    ring[ring_w % RING_N] = s;
    __asm__ volatile("" ::: "memory");  /* the sample in place before the count */
    ring_w++;
}

/* the GPS's date and time, 0 0 if it has none */
static void stamp(uint16_t *date, uint16_t *time)
{
    if (gps.time_ok && gps.year >= 2020 && gps.year < 2100) {
        *date = rec_fat_date(gps.year, gps.month, gps.day);
        *time = rec_fat_time(gps.hh, gps.mm, gps.ss);
    } else {
        *date = 0;
        *time = 0;
    }
}

/* a decoded frame kept, and (SAVE) queued for the card */
static void keep(const char *tnc2, int32_t offset_dhz)
{
    struct cube_frame f;
    int save, n;

    taskENTER_CRITICAL();
    cube_frames_add(&frames, tnc2, offset_dhz, tuned);
    st.n = frames.n;
    st.seq++;
    save = st.save;
    f = *cube_frames_at(&frames, 0);    /* the one just added */
    taskEXIT_CRITICAL();
    if (!save)
        return;
    n = cube_record(rec, sizeof rec, &f);
    taskENTER_CRITICAL();
    if (n > 0 && queued + n <= QUEUE) {
        memcpy(queue + queued, rec, (unsigned)n);
        queued += n;
        queued_recs++;
    } else if (n > 0) {
        st.card_lost++;
        st.seq++;
    }
    taskEXIT_CRITICAL();
}

/* re-init the decoder for the current centre and scramble */
static void apply(void)
{
    int centre, scr, bw;

    taskENTER_CRITICAL();
    centre = cfg.centre_hz;
    scr = cfg.scrambled;
    bw = cfg.loop_bw;
    taskEXIT_CRITICAL();
    st.bad = sbx_bpsk1200_init(RATE, centre, scr) != 0;
    sbx_bpsk1200_set_loop_bw(bw);
    taskENTER_CRITICAL();
    st.centre_hz = centre;
    st.scrambled = scr;
    st.loop_bw = bw;
    st.seq++;
    taskEXIT_CRITICAL();
}

static void cubesat_task(void *arg)
{
    uint32_t r, applied, done = 0, us = 0;
    char line[CUBE_TNC2_MAX];

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the library is hard-float */
    while (app_kit_radio_up() == 0)     /* the radio first: the settings read, the feed */
        vTaskDelay(pdMS_TO_TICKS(100));
    applied = cfg_gen;
    apply();
    kit_rx_audio(KIT_RX_MAIN, cubesat_rx_sample);
    r = ring_w;
    taskENTER_CRITICAL();
    st.run = 1;
    taskEXIT_CRITICAL();
    for (;;) {
        uint32_t wr, g;

        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        g = cfg_gen;
        if (g != applied) {             /* a setting changed: re-init */
            applied = g;
            apply();
            r = ring_w;                 /* the audio before the change is dropped */
        }
        wr = ring_w;
        if (wr - r > RING_N - BLK) {    /* fallen behind: the oldest gone */
            uint32_t drop = wr - r - (RING_N - BLK);

            r += drop;
            taskENTER_CRITICAL();
            st.lost += drop;
            taskEXIT_CRITICAL();
        }
        while (wr - r >= BLK) {
            int16_t blk[BLK];
            uint32_t t;

            for (int i = 0; i < BLK; i++)
                blk[i] = ring[(r + i) % RING_N];
            r += BLK;
            t = ticks();
            sbx_bpsk1200_push(blk, BLK);
            us += (ticks() - t) / (TICKS_PER_MS / 1000);
            if ((done += BLK) >= RATE) {        /* a second of audio: its decode time */
                taskENTER_CRITICAL();
                st.us_per_s = us;
                taskEXIT_CRITICAL();
                done = us = 0;
            }
        }
        while (sbx_bpsk1200_waiting() > 0) {
            int32_t off = sbx_bpsk1200_offset_dhz();

            if (sbx_bpsk1200_read_tnc2(line, sizeof line) > 0)
                keep(line, off);
        }
        {
            struct sbx_bpsk1200_counts c;
            int lk = sbx_bpsk1200_locked();
            int32_t off = sbx_bpsk1200_offset_dhz();

            sbx_bpsk1200_counts(&c);
            taskENTER_CRITICAL();
            st.locked = lk;
            st.offset_dhz = off;
            st.counts = c;
            st.stack_free = (uint32_t)uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t);
            taskEXIT_CRITICAL();
        }
    }
}

int cubesat_rx_start(void)
{
    if (task)
        return 0;
    if (xTaskCreate(cubesat_task, "cubesat", STACK, 0, tskIDLE_PRIORITY + 1, &task) != pdPASS) {
        LOGE("no room for the decode task");
        return -1;
    }
    return 0;
}

void cubesat_rx_stop(void)
{
    kit_rx_audio(KIT_RX_MAIN, 0);
}

void cubesat_rx_status(struct cubesat_status *s)
{
    taskENTER_CRITICAL();
    *s = st;
    taskEXIT_CRITICAL();
}

int cubesat_rx_frame(int i, struct cube_frame *out)
{
    const struct cube_frame *f;
    int ok = 0;

    taskENTER_CRITICAL();
    f = cube_frames_at(&frames, i);
    if (f) {
        *out = *f;
        ok = 1;
    }
    taskEXIT_CRITICAL();
    return ok ? 0 : -1;
}

void cubesat_rx_clear(void)
{
    taskENTER_CRITICAL();
    cube_frames_clear(&frames);
    st.n = 0;
    st.seq++;
    taskEXIT_CRITICAL();
}

void cubesat_rx_set_centre(int hz)
{
    if (hz < CUBE_CENTRE_LO)
        hz = CUBE_CENTRE_LO;
    if (hz > CUBE_CENTRE_HI)
        hz = CUBE_CENTRE_HI;
    taskENTER_CRITICAL();
    if (cfg.centre_hz != hz) {
        cfg.centre_hz = hz;
        cfg_gen++;
        cfg_dirty = 1;
    }
    taskEXIT_CRITICAL();
}

void cubesat_rx_set_scrambled(int on)
{
    on = on != 0;
    taskENTER_CRITICAL();
    if (cfg.scrambled != on) {
        cfg.scrambled = on;
        cfg_gen++;
        cfg_dirty = 1;
    }
    taskEXIT_CRITICAL();
}

void cubesat_rx_set_loop_bw(int hz)
{
    if (hz < CUBE_LOOP_LO)
        hz = CUBE_LOOP_LO;
    if (hz > CUBE_LOOP_HI)
        hz = CUBE_LOOP_HI;
    taskENTER_CRITICAL();
    if (cfg.loop_bw != hz) {
        cfg.loop_bw = hz;
        cfg_gen++;
        cfg_dirty = 1;
    }
    taskEXIT_CRITICAL();
}

void cubesat_rx_set_save(int on)
{
    on = on != 0;
    taskENTER_CRITICAL();
    if (cfg.save != on) {
        cfg.save = on;
        st.save = on;
        st.seq++;
        cfg_dirty = 1;
    }
    taskEXIT_CRITICAL();
}

void cubesat_rx_set_tuned(const char *sat)
{
    int k = 0;

    taskENTER_CRITICAL();
    for (; sat && sat[k] && k < CUBE_NAME - 1; k++)
        tuned[k] = sat[k];
    tuned[k] = 0;
    for (k = 0; k < CUBE_NAME; k++)
        st.tuned[k] = tuned[k];
    st.seq++;
    taskEXIT_CRITICAL();
}

void cubesat_rx_sats(struct cube_sat_list *out)
{
    taskENTER_CRITICAL();
    *out = sats;
    taskEXIT_CRITICAL();
}

/* -------------------------------------------------------- the card owner */

/* CUBESAT.TXT (CONFIG) read into the settings, if it is there */
static void read_cfg(void)
{
    uint32_t dir, cl, size;
    static char buf[CFG_MAX];
    struct cube_cfg c;

    cube_cfg_defaults(&c);
    if (!sdp_find(SDP_CONFIG, CUBE_CFG_FILE, &dir, &cl, &size) && size && size < CFG_MAX) {
        if (!fat_load(cl, size, (uint8_t *)buf, sizeof buf / 512 * 512 + 512))
            cube_cfg_parse(buf, (int)size, &c);
    }
    taskENTER_CRITICAL();
    cfg = c;
    cfg_gen++;                          /* the decode task applies it */
    cfg_dirty = 0;                      /* loaded, not changed */
    st.save = c.save;
    st.seq++;
    taskEXIT_CRITICAL();
}

/* SATS.TXT (\IC-705\SAT) read and parsed, if it is there */
static void read_sats(void)
{
    uint32_t dir, cl, size;
    int state = -1;
    static struct cube_sat_list parsed;

    parsed.n = 0;
    if (!ic705_dir) {
        state = -2;
    } else if (fat_find_in(ic705_dir, SDP_SAT_DIR, 1, &dir, &size)) {
        state = -1;
    } else if (fat_find_in(dir, SDP_SAT_SATS, 0, &cl, &size)) {
        state = -1;
    } else {
        if (size > sizeof sats_buf)
            size = sizeof sats_buf;
        if (!fat_load(cl, size, (uint8_t *)sats_buf, sizeof sats_buf / 512 * 512)) {
            cube_sats_parse(sats_buf, (int)size, &parsed);
            state = 1;
        } else {
            state = -1;
        }
    }
    taskENTER_CRITICAL();
    sats = parsed;
    st.sats_state = state;
    st.sat_count = parsed.n;
    st.seq++;
    taskEXIT_CRITICAL();
}

void cubesat_rx_card_ready(void)
{
    read_cfg();
    read_sats();
}

static void save_cfg(void)
{
    uint32_t dir;
    uint16_t date, time;
    static char buf[CFG_MAX];
    struct cube_cfg c;
    int n, r;

    taskENTER_CRITICAL();
    c = cfg;
    cfg_dirty = 0;
    taskEXIT_CRITICAL();
    if (!ic705_dir)
        return;
    n = cube_cfg_format(buf, sizeof buf, &c);
    if (n <= 0)
        return;
    stamp(&date, &time);
    if (!date)
        date = DATE;
    if ((r = sdp_write_dir(SDP_CONFIG, date, time, &dir)))
        return;
    r = fat_done(fat_write(dir, CUBE_CFG_FILE, (const uint8_t *)buf, (uint32_t)n, date, time));
    if (r)
        LOGW("%s: not saved: %s", CUBE_CFG_FILE, error_name(r));
}

static void write_frames(void)
{
    uint32_t dir, cl, size;
    uint16_t date, time;
    int n, k, r;

    taskENTER_CRITICAL();
    n = queued;
    k = queued_recs;
    if (n) {
        memcpy(wbuf, queue, (unsigned)n);
        queued = queued_recs = 0;
    }
    taskEXIT_CRITICAL();
    if (!n)
        return;
    if (!ic705_dir) {
        taskENTER_CRITICAL();
        st.error = E_NOCARD;
        st.card_lost += (uint32_t)k;
        st.seq++;
        taskEXIT_CRITICAL();
        return;
    }
    stamp(&date, &time);
    if (!date)
        date = DATE;
    if ((r = sdp_write_dir(SDP_LOGS, date, time, &dir))) {
        taskENTER_CRITICAL();
        st.error = r;
        st.card_lost += (uint32_t)k;
        st.seq++;
        taskEXIT_CRITICAL();
        return;
    }
    if (!fat_find_in(dir, CUBE_LOG_FILE, 0, &cl, &size) && cube_rotate_due(size, (uint32_t)n)) {
        r = fat_delete(dir, CUBE_LOG_OLD);
        if (!r || r == E_NOFILE)
            r = fat_rename(dir, CUBE_LOG_FILE, CUBE_LOG_OLD);
        if (r) {
            LOGW("%s not moved to %s: %s", CUBE_LOG_FILE, CUBE_LOG_OLD, error_name(r));
            taskENTER_CRITICAL();
            st.error = r;
            st.card_lost += (uint32_t)k;
            st.seq++;
            taskEXIT_CRITICAL();
            return;
        }
    }
    r = fat_done(fat_append(dir, CUBE_LOG_FILE, (const uint8_t *)wbuf, (uint32_t)n, date, time));
    taskENTER_CRITICAL();
    st.error = r;
    if (r)
        st.card_lost += (uint32_t)k;
    else
        st.written += (uint32_t)k;
    st.seq++;
    taskEXIT_CRITICAL();
    if (r)
        LOGW("%s: %d records not written: %s", CUBE_LOG_FILE, k, error_name(r));
}

void cubesat_rx_card_poll(void)
{
    if (cfg_dirty)
        save_cfg();
    write_frames();
}

int cubesat_rx_card_busy(void)
{
    return queued != 0;
}

/* MENU > DIGITAL > APPS: the card's side and the way back; see apps.h */
#include "FreeRTOS.h"
#include "task.h"
#include "app_tiles.h"
#include "apps.h"
#include "cp_tune.h"
#include "board.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "civil.h"
#include "qso_time.h"
#include "timeset.h"
#include "log.h"
#include "qso_log.h"
#include "radio.h"
#include "remote.h"
#include "remote_task.h"
#include "sd_paths.h"
#include "tx_enable.h"
#include "update.h"
#include "web.h"
#include "wifi.h"

#undef LOG_TAG
#define LOG_TAG "apps"

#define HEAD 512

/* shared: under a critical section */
static struct {
    int state;                          /* APPS_* */
    int scan;                           /* asked */
    int n;
    struct apps_entry list[APPS_MAX];
    volatile int look, looked;          /* asked which tiles' files are there; answered once */
    uint64_t there;                     /* a bit a line of app_tiles.c */
    unsigned there_seq;
    char go[APP_FILE_MAX + 1];          /* START asked for this file */
    uint32_t hz;
    int mode, page;
    uint32_t utc, utc_ms;               /* START's time (0 not known), and when it was asked, task ms */
    struct launch_in in;                /* what to tell the app */
    const char *note;                   /* START's refusal, for the gui */
    char sure[APP_FILE_MAX + 1];        /* apps_ends_remote was said of this file, */
    uint32_t sure_ms;                   /* then, task ms; "" no */
} s;

static struct handover back;
static int back_ok;
static int back_moved;                  /* ... it left the radio on another frequency than it found */
static struct launch_out back_out;      /* what the app handed back */
static int log_at, log_tries;           /* its log records written so far; the card failed so often */
static uint8_t part[APPS_PART];         /* the remote task's: the CRC read */

void apps_back_take(void)
{
    uint32_t seq;
    int r;

    memset(&back_out, 0, sizeof back_out);
    back_moved = 0;
    log_at = log_tries = 0;
    back_ok = handover_take(HANDOVER, &back);
    launch_clear(LAUNCH_IN(LAUNCH_BLOCK));
    seq = back_ok ? handover_seq(&back) : 0;
    r = seq ? launch_out_get(LAUNCH_OUT(LAUNCH_BLOCK), seq, &back_out) : LAUNCH_NONE;
    if (!back_out.n_log)
        launch_clear(LAUNCH_OUT(LAUNCH_BLOCK));     /* else kept until they are on the card */
    if (!back_ok)
        return;
    if (back_out.has_tuned && radio_can_tune(back_out.tuned.hz) &&
        (!back_out.tuned.mode || radio_mode_ok(back_out.tuned.mode - 1, back_out.tuned.hz))) {
        back_moved = back.hz != back_out.tuned.hz;
        back.hz = back_out.tuned.hz;
        if (back_out.tuned.mode)
            back.mode = back_out.tuned.mode;
    }
    LOGI("back from %s: %lu Hz, mode %d, page %d; its block: %s, %u log records", back.app, (unsigned long)back.hz,
         back.mode - 1, back.page, launch_why(r), back_out.n_log);
}

const char *apps_back_msg(void)
{
    static char msg[LAUNCH_MSG_MAX + 1];

    memcpy(msg, back_out.msg, sizeof msg);
    back_out.msg[0] = 0;
    return msg;
}

int apps_back_moved(void)
{
    return back_moved;
}

int apps_back(struct handover *h)
{
    if (back_ok && h)
        *h = back;
    return back_ok;
}

void apps_scan(void)
{
    taskENTER_CRITICAL();
    s.scan = 1;
    if (s.state != APPS_STARTING)
        s.state = APPS_SCANNING;
    taskEXIT_CRITICAL();
}

int apps_state(void)
{
    return s.state;
}

int apps_count(void)
{
    return s.n;
}

void apps_look(void)
{
    s.look = 1;
}

int apps_there(int tile)
{
    int r;

    taskENTER_CRITICAL();               /* 64 bits: two loads */
    r = !s.looked || tile < 0 ? -1 : (int)(s.there >> tile & 1);
    taskEXIT_CRITICAL();
    return r;
}

unsigned apps_there_seq(void)
{
    return s.there_seq;
}

int apps_list(struct apps_entry *out, int max)
{
    int n;

    taskENTER_CRITICAL();
    n = s.n < max ? s.n : max;
    for (int i = 0; i < n; i++)
        out[i] = s.list[i];
    taskEXIT_CRITICAL();
    return n;
}

int apps_start(const char *file, uint32_t hz, int mode, int page, uint32_t utc)
{
    return apps_start_with(file, hz, mode, page, utc, 0);
}

int apps_start_with(const char *file, uint32_t hz, int mode, int page, uint32_t utc, const struct launch_in *in)
{
    int r = -1;

    if (!app_image_name_ok(file))
        return -1;
    taskENTER_CRITICAL();
    if (s.state != APPS_STARTING && !s.go[0]) {
        memcpy(s.go, file, strlen(file) + 1);
        s.hz = hz;
        s.mode = mode;
        s.page = page;
        s.utc = utc;
        s.utc_ms = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
        if (in)
            s.in = *in;
        else
            launch_in_init(&s.in);
        s.state = APPS_STARTING;
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

const char *apps_note(void)
{
    const char *n;

    taskENTER_CRITICAL();
    n = s.note;
    s.note = 0;
    taskEXIT_CRITICAL();
    return n ? n : "";
}

/* ------------------------------------------------------- the remote task */

const char apps_not_there[] = "not on the card now";

const char apps_ends_remote[] = "it ends the remote control (START again: yes)";

int apps_asks(const char *file)
{
    uint32_t now = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
    int told;

    if (!web_browsers() && !wifi_clients())
        return 0;
    taskENTER_CRITICAL();
    told = s.sure[0] && !strcmp(s.sure, file) && now - s.sure_ms < APPS_SURE_MS;
    taskEXIT_CRITICAL();
    return !told;
}

/* the remote task: @file asked about (or, with "", nothing) */
static void sure_set(const char *file)
{
    taskENTER_CRITICAL();
    memcpy(s.sure, file, strlen(file) + 1);
    s.sure_ms = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
    taskEXIT_CRITICAL();
}

const char *apps_check(uint32_t dir, const char *file, uint32_t size, struct apps_entry *e)
{
    struct app_info info;
    struct fat_reader rd;
    uint32_t cl, sz, crc = 0, at;
    const char *why;

    memset(e, 0, sizeof *e);
    memcpy(e->file, file, strlen(file) < APP_FILE_MAX ? strlen(file) + 1 : APP_FILE_MAX);
    e->size = size;
    if (!app_image_name_ok(file))
        return e->why = "not an app's file name";
    if (fat_find_in(dir, file, 0, &cl, &sz) || sz != size)
        return e->why = "cannot be read";
    if (size < HEAD)
        return e->why = "too short";
    fat_reader_open(&rd, cl, sz);
    if (fat_read_at(&rd, 0, part, HEAD))
        return e->why = "cannot be read";
    if ((why = app_image_check(part, size, APP_MAX, &info)))
        return e->why = why;
    for (at = HEAD; at < HEAD + info.size; at += APPS_PART) {
        uint32_t n = HEAD + info.size - at < APPS_PART ? HEAD + info.size - at : APPS_PART;

        if (fat_read_at(&rd, at, part, n))
            return e->why = "cannot be read";
        crc = crc32_more(crc, part, n);
    }
    if (crc != info.image_crc)
        return e->why = "damaged: its checksum does not match";
    memcpy(e->name, info.name, sizeof e->name);
    memcpy(e->version, info.version, sizeof e->version);
    memcpy(e->maker, info.maker, sizeof e->maker);
    e->flags = info.flags;
    e->knows = info.knows;
    return 0;
}

/* the listing: the folder's names first, then one of them checked a turn */
static struct scan_ctx {
    int n, at;                          /* at: the next to check; >= n: none left */
    uint32_t dir;
    uint64_t there;
    char names[APPS_MAX][APP_FILE_MAX + 1];
    uint32_t sizes[APPS_MAX];
} sc;

static int is_bin(const char *name)
{
    int n = (int)strlen(name);

    return n > 4 && n <= APP_FILE_MAX && !strcmp(name + n - 4, ".BIN");
}

static void each(const char *name, uint32_t size, int is_dir, void *ctx)
{
    struct scan_ctx *c = ctx;
    int t;

    if (is_dir || !is_bin(name))
        return;
    if ((t = app_tile_of(name)) >= 0)
        c->there |= 1ull << t;
    if (c->n >= APPS_MAX)
        return;
    memcpy(c->names[c->n], name, strlen(name) + 1);
    c->sizes[c->n++] = size;
}

/* \IC-705\APPS: 0 and *@dir, else why not */
static const char *apps_dir(uint32_t *dir)
{
    uint32_t size;

    if (!ic705_dir && card_open())
        return "no card";
    if (fat_find_in(ic705_dir, SDP_APPS_DIR, 1, dir, &size))
        return "no " SDP_OLD_PATH "\\" SDP_APPS_DIR " folder";
    return 0;
}

/* the folder read: its .BIN names into sc, and which tiles' files are there */
static void folder(void)
{
    uint64_t all = 0;

    memset(&sc, 0, sizeof sc);
    if (!apps_dir(&sc.dir))
        fat_dir(sc.dir, each, &sc);
    for (int i = 0; app_tile_at(i); i++)
        all |= 1ull << i;
    taskENTER_CRITICAL();
    if (sc.there != (s.looked ? s.there : all))
        s.there_seq++;                  /* not for the first look that finds them all */
    s.there = sc.there;
    s.looked = 1;
    taskEXIT_CRITICAL();
}

/* the next file checked, and listed; after the last: all of them */
static void scan_step(void)
{
    static struct apps_entry e;
    int have = sc.at < sc.n;

    if (have)
        apps_check(sc.dir, sc.names[sc.at], sc.sizes[sc.at], &e);
    sc.at++;
    taskENTER_CRITICAL();
    if (have)
        s.list[s.n++] = e;
    if (sc.at >= sc.n && s.state == APPS_SCANNING)
        s.state = APPS_LISTED;
    taskEXIT_CRITICAL();
}

/* the launch block for this start (lib/launch.h), tied to the hand-over by
 * a number of its own; the OUT half as none, for the app's kit to begin */
static void launch_put(void)
{
    uint32_t seq = (uint32_t)xTaskGetTickCount() & 0xFFFFFF;

    seq += !seq;
    launch_clear(LAUNCH_OUT(LAUNCH_BLOCK));
    if (handover_set_seq(HANDOVER, seq))
        return;
    if (launch_in_put(LAUNCH_IN(LAUNCH_BLOCK), seq, &s.in))     /* the channel is before the arguments */
        LOGW("not all of the app's arguments fitted");
}

static void go(void)
{
    static struct apps_entry e;
    char file[APP_FILE_MAX + 1];
    const char *why;
    uint32_t dir, cl, size;

    taskENTER_CRITICAL();
    memcpy(file, s.go, sizeof file);
    taskEXIT_CRITICAL();
    why = upd_working() ? "an update is downloading: try again when it is done" : apps_dir(&dir);
    if (!why && fat_find_in(dir, file, 0, &cl, &size))
        why = apps_not_there;
    if (!why)
        why = apps_check(dir, file, size, &e);  /* again: the card may have changed */
    if (!why && fat_find_in(ic705_dir, SDP_BOOT, 0, &cl, &size))
        why = SDP_BOOT " is not on the card";   /* before anything is stopped */
    if (!why && apps_asks(file)) {
        sure_set(file);
        why = apps_ends_remote;
    } else {
        sure_set("");                   /* a yes counts once */
    }
    if (!why && handover_put(HANDOVER, s.hz, s.mode + 1, s.page, file,
                             s.utc ? s.utc + ((uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS) - s.utc_ms) / 1000
                                   : 0))
        why = "not an app's file name";
    if (!why) {
        int on;

        cp_tune_close();                /* no code plug pick after what is carried */
        on = cp_tune_carry(&s.in.cp);   /* the channel the radio is on */
        s.in.has_cp = on > 0;
        if (on < 0) {
            struct handover gone;

            why = "a code plug channel is being set or left: try again";
            handover_take(HANDOVER, &gone);     /* stayed: as below */
        }
    }
    if (!why) {
        int carry = tx_enable_carry();  /* Transmit and TX on Test FPGA, RAM only (tx_enable.h) */

        if ((carry & TX_CARRY_CP) && !(e.knows & APP_K_CP) && (carry & TX_CARRY_ON)) {
            carry &= ~TX_CARRY_ON;      /* it would key there as on any frequency */
            LOGW("%s does not know the code plug channel the radio is on: Transmit OFF in it", file);
        }
        handover_set_tx(HANDOVER, carry);
        launch_put();
    }
    if (!why) {
        LOGI("starting %s (%s %s)", file, e.name, e.version);
        remote_task_run_app(file);      /* gone, unless BOOT.BIN cannot be loaded */
        {
            struct handover gone;

            handover_take(HANDOVER, &gone);     /* stayed: the hand-over wiped, and the block */
            launch_clear(LAUNCH_IN(LAUNCH_BLOCK));
            launch_clear(LAUNCH_OUT(LAUNCH_BLOCK));
        }
        why = "BOOT.BIN could not be loaded";
    }
    LOGW("%s not started: %s", file, why);
    taskENTER_CRITICAL();
    s.note = why;
    s.go[0] = 0;
    s.state = APPS_LISTED;
    taskEXIT_CRITICAL();
}

/* one of the app's log records into the one whole-radio logbook a turn,
 * through qso_save (qso_log.h); the block wiped after the last. A record
 * not ADIF, or one the logbook reader cannot parse, is left out; a record
 * the logbook queue has no room for is tried again next turn, and after
 * LOG_TRIES turns the block is given up (said in the log). APPLOG.ADI is
 * no longer written: an old one is left for the LOG app to import. */
#define LOG_TRIES 3

/* a YYYYMMDD date and HHMMSS time to Unix seconds */
static uint32_t to_unix(uint32_t date, uint32_t time)
{
    int y = (int)(date / 10000), mo = (int)(date / 100 % 100), d = (int)(date % 100);
    int hh = (int)(time / 10000), mm = (int)(time / 100 % 100), ss = (int)(time % 100);

    return (uint32_t)(sat_days_from_civil(y, mo, d) * 86400 + hh * 3600 + mm * 60 + ss);
}

/* A card app (kit_out_qso) has no clock the logbook trusts, so it leaves
 * QSO_DATE/TIME_ON as a fixed placeholder at the start of the record. Stamp
 * it here with the time the contact was made: the UTC the radio has now
 * minus the record's age in seconds, which the app wrote in a fixed
 * <APP_SBX_AGE:6> field right after the placeholder (kit_launch_finalize).
 * The age field is stripped before the record is logged; the record's
 * length may shrink, so the new length is returned. The lengths and offsets
 * are fixed, so the stamp is an in-place overwrite that keeps the record
 * valid. When no time is known (src 'M') the placeholder is left and the
 * contact is marked by the logbook. A record an app stamped itself (a real
 * QSO_DATE, or no placeholder at all) is left as it is. */
#define AGE_TAG "<APP_SBX_AGE:6>"
#define AGE_LEN (int)(sizeof AGE_TAG - 1 + 6)   /* the tag plus six digits */
static int log_stamp_time(char *t, int n)
{
    uint32_t date = 0, time = 0, age = 0;
    char src = 'M', buf[9];
    int have_age = 0, i;

    if (n < 37 || memcmp(t, "<QSO_DATE:8>00000000<TIME_ON:6>000000", 37) != 0)
        return n;
    if (n >= 37 + AGE_LEN && memcmp(t + 37, AGE_TAG, sizeof AGE_TAG - 1) == 0) {
        have_age = 1;
        for (i = 0; i < 6; i++) {
            char c = t[37 + (int)(sizeof AGE_TAG - 1) + i];
            if (c < '0' || c > '9') {
                have_age = 0;
                break;
            }
            age = age * 10 + (uint32_t)(c - '0');
        }
    }
    qso_time_now(&date, &time, &src);
    if (date) {                         /* a time is known: stamp now - age */
        uint32_t u = to_unix(date, time);
        struct timeset_tm tm;

        if (have_age && age <= u)
            u -= age;
        timeset_civil(u, &tm);
        date = (uint32_t)(tm.year * 10000 + tm.month * 100 + tm.day);
        time = (uint32_t)(tm.hh * 10000 + tm.mm * 100 + tm.ss);
        format(buf, sizeof buf, "%08lu", (unsigned long)date);
        memcpy(t + 12, buf, 8);
        format(buf, sizeof buf, "%06lu", (unsigned long)time);
        memcpy(t + 31, buf, 6);
    }
    /* the private age field never reaches the logbook, time known or not */
    if (have_age) {
        memmove(t + 37, t + 37 + AGE_LEN, (size_t)(n - 37 - AGE_LEN) + 1);
        n -= AGE_LEN;
    }
    return n;
}

static void log_poll(void)
{
    char t[LAUNCH_LOG_MAX + 2];
    int n, r;

    if (log_at >= back_out.n_log)
        return;
    n = launch_out_log(LAUNCH_OUT(LAUNCH_BLOCK), handover_seq(&back), log_at, t, sizeof t - 1);
    if (n < 0) {                        /* overwritten meanwhile (the console's load) */
        LOGW("the app's log records are gone: %d of %u written", log_at, back_out.n_log);
        back_out.n_log = 0;
    } else if (n = log_stamp_time(t, n), !launch_adif_ok(t, (unsigned)n)) {
        LOGW("log record %d from %s is not ADIF: left out", log_at + 1, back.app);
        log_at++;
    } else {
        r = qso_save_adif(t, n);        /* into the one whole-radio logbook */
        if (r > 0) {
            log_at++;
            log_tries = 0;
        } else if (++log_tries >= LOG_TRIES) {
            LOGE("%d log records from %s not logged (logbook busy)", back_out.n_log - log_at, back.app);
            back_out.n_log = 0;
        }
        /* else: the logbook queue is full or not ready: tried again next turn */
    }
    if (log_at >= back_out.n_log)
        launch_clear(LAUNCH_OUT(LAUNCH_BLOCK));
}

void apps_card_poll(void)
{
    int want_scan, want_go, want_look;

    if (remote_busy())
        return;
    log_poll();
    if (log_at < back_out.n_log)
        return;                         /* the last app's contacts first: a START wipes the block */
    taskENTER_CRITICAL();
    want_go = s.go[0] != 0;
    want_scan = !want_go && s.scan;
    if (want_scan) {
        s.scan = 0;
        s.n = 0;
        s.state = APPS_SCANNING;
    }
    want_look = s.look;
    s.look = 0;
    taskEXIT_CRITICAL();
    if (want_go) {
        sc.at = sc.n;                    /* a listing still going: ended (START's refusal asks again) */
        go();
    } else if (want_scan) {
        folder();
    } else if (want_look && sc.at >= sc.n) {
        folder();
        sc.at = sc.n;
    } else if (s.state == APPS_SCANNING) {
        scan_step();
    }
}

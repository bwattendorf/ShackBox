/* P25 TRUNK: the run side. See p25t_run.h. Receive only. */
#include "FreeRTOS.h"
#include "task.h"
#include "p25t_run.h"
#include "p25_trunk.h"
#include "errors.h"
#include "fat.h"
#include "kit_disc.h"
#include "kit_radio.h"
#include "lib.h"
#include "log.h"
#include "modes.h"
#include "remote.h"
#include "sd_paths.h"
#include "voc_cmd.h"

#undef LOG_TAG
#define LOG_TAG "p25t"

#define CONF_MAX   (16u * 1024u)        /* TRUNK.CSV read at most this far (sd_paths.h TRUNK_FILE) */
#define PATH       KIT_DISC_12K5        /* the 12.5 kHz discriminator path, as P25 C4FM */

/* ------------------------------------------------------------ shared */

/* the follower's config and driver: the discriminator task owns them
 * (do_setup/rx_samples); the remote task fills conf only while resetup is
 * clear, then sets resetup for the discriminator task to take it up */
static struct p25t_conf conf;
static struct p25_trunk trunk;
static volatile int resetup;            /* the discriminator task must set up again */

/* talk group names (NAME lines), read with conf by the remote task */
static struct {
    uint16_t tg;
    char name[P25T_NAME];
} names[P25T_NAMES];
static int n_names;

/* under a critical section: the screen's copy and what the keys ask */
static struct p25t_view view = { .seq = 1 };
static struct p25t_summary summary;
static struct {
    int hold, lock, clear;              /* a key was pressed */
} ask;
static volatile int want_reload;        /* a reload was asked (the remote task) */

/* the discriminator task's own run-time overrides (not shared) */
static uint16_t hold_tg;                /* follow only this one, 0 none */
static uint16_t rt_lock[P25T_RT_LOCK];
static int n_rt_lock;
static uint16_t last_tg;                /* the active or last talk group, for HOLD/LOCK */

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* ------------------------------------------------------------ the card (remote task) */

/* "NAME,<tg>,<text>": the tg (decimal), then everything after the second
 * comma as the name (so a comma in the name is kept). Case of the keyword
 * ignored. Fills names[]; returns 1 if it was a NAME line. */
static int name_line(const char *p, int n)
{
    uint32_t tg = 0;
    int i = 0, got = 0;
    const char *name;
    int name_n;

    while (i < n && (p[i] == ' ' || p[i] == '\t'))
        i++;
    if (n - i < 5 || (p[i] | 0x20) != 'n' || (p[i + 1] | 0x20) != 'a' || (p[i + 2] | 0x20) != 'm' ||
        (p[i + 3] | 0x20) != 'e' || p[i + 4] != ',')
        return 0;
    i += 5;
    while (i < n && p[i] >= '0' && p[i] <= '9') {
        tg = tg * 10 + (uint32_t)(p[i] - '0');
        i++;
        got = 1;
    }
    if (!got || i >= n || p[i] != ',')
        return 1;                       /* a NAME line, but no usable tg: skip it */
    i++;                                /* past the second comma */
    name = p + i;
    name_n = n - i;
    while (name_n > 0 && (name[name_n - 1] == ' ' || name[name_n - 1] == '\t' || name[name_n - 1] == '\r'))
        name_n--;
    while (name_n > 0 && (*name == ' ' || *name == '\t')) {
        name++;
        name_n--;
    }
    if (!tg || tg > 0xFFFF || name_n <= 0 || n_names >= P25T_NAMES)
        return 1;
    names[n_names].tg = (uint16_t)tg;
    if (name_n > P25T_NAME - 1)
        name_n = P25T_NAME - 1;
    memcpy(names[n_names].name, name, (unsigned)name_n);
    names[n_names].name[name_n] = 0;
    n_names++;
    return 1;
}

/* the app's own second pass over the buffer for NAME lines (the engine
 * reader skips them). One line at a time. */
static void read_names(const char *buf, int len)
{
    int start = 0;

    n_names = 0;
    for (int i = 0; i <= len; i++) {
        if (i == len || buf[i] == '\n') {
            if (i > start)
                name_line(buf + start, i - start);
            start = i + 1;
        }
    }
}

static int cb_can_tune(uint32_t hz)
{
    return kit_rx_can(KIT_RX_MAIN, hz, PATH);
}

/* read TRUNK.CSV into conf, names and the summary */
static void read_conf(void)
{
    static char buf[CONF_MAX];          /* the remote task's: the file, sectors whole */
    struct p25t_rd rd;
    struct p25t_summary s;
    uint32_t dir, cl, size;
    int found = 0, err = 0;

    memset(&s, 0, sizeof s);
    p25t_conf_clear(&conf);
    n_names = 0;
    if (!sdp_find(SDP_CONFIG, TRUNK_FILE, &dir, &cl, &size)) {
        found = 1;
        if (size > CONF_MAX)
            size = CONF_MAX;            /* the first part only */
        if (size && (err = fat_load(cl, size, (uint8_t *)buf, sizeof buf / 512 * 512))) {
            LOGW(TRUNK_FILE ": %s", error_name(err));
            size = 0;
        }
        if (size) {
            p25t_rd_init(&rd, &conf, cb_can_tune);
            p25t_rd_feed(&rd, buf, (int)size);
            p25t_rd_end(&rd);
            read_names(buf, (int)size);
        }
    }
    s.found = found;
    s.err = err;
    s.n_cc = conf.n_cc;
    s.n_tg = conf.n_tg;
    s.unlisted = conf.unlisted;
    s.nac = conf.nac;
    s.rows = conf.rows;
    s.bad = conf.bad;
    s.n_names = n_names;
    taskENTER_CRITICAL();
    summary = s;
    taskEXIT_CRITICAL();
}

void p25t_run_card_ready(void)
{
    read_conf();
    resetup = 1;                        /* the discriminator task sets the follower up */
}

void p25t_run_card_poll(void)
{
    if (want_reload) {
        want_reload = 0;
        read_conf();
        resetup = 1;
    }
}

/* ------------------------------------------------------------ the follower (discriminator task) */

static int rt_locked(uint16_t tg)
{
    for (int i = 0; i < n_rt_lock; i++)
        if (rt_lock[i] == tg)
            return 1;
    return 0;
}

/* install the talk groups into the follower from conf, with the run-time
 * hold and lockouts applied (the discriminator task) */
static void apply_tgs(void)
{
    sbx_p25t_tg_clear();
    if (hold_tg) {
        sbx_p25t_tg_add(hold_tg, 15, 0);
        sbx_p25t_follow_unlisted(0);    /* only the held one */
        return;
    }
    for (int i = 0; i < conf.n_tg; i++) {
        int deny = conf.tg[i].deny || rt_locked(conf.tg[i].tg);

        sbx_p25t_tg_add(conf.tg[i].tg, conf.tg[i].priority, deny);
    }
    /* a run-time lockout for a talk group not in the file: add it denied so
     * an unlisted-follow run still skips it */
    for (int i = 0; i < n_rt_lock; i++) {
        int in_file = 0;

        for (int j = 0; j < conf.n_tg; j++)
            if (conf.tg[j].tg == rt_lock[i])
                in_file = 1;
        if (!in_file)
            sbx_p25t_tg_add(rt_lock[i], 0, 1);
    }
    sbx_p25t_follow_unlisted(conf.unlisted);
}

static void cb_tune(uint32_t hz, int mode)
{
    kit_rx_tune(KIT_RX_MAIN, hz, mode);
}

static void do_setup(void)
{
    p25_trunk_rx_range_clear();         /* no ranges: the cellular/blocked bands still
                                         * refused, and cb_can_tune is the final gate */
    p25_trunk_setup(&trunk, &conf, cb_can_tune, cb_tune, PATH);
    apply_tgs();
    p25_trunk_start(&trunk, now_ms());
}

static void lis_start(void)
{
    resetup = 0;
    do_setup();
}

/* act on a key's request (the discriminator task, between feeds) */
static void serve_asks(void)
{
    int hold, lock, clear;

    taskENTER_CRITICAL();
    hold = ask.hold;
    lock = ask.lock;
    clear = ask.clear;
    ask.hold = ask.lock = ask.clear = 0;
    taskEXIT_CRITICAL();
    if (clear) {
        hold_tg = 0;
        n_rt_lock = 0;
        apply_tgs();
    }
    if (hold) {
        hold_tg = hold_tg ? 0 : last_tg;        /* toggle on the active/last talk group */
        apply_tgs();
    }
    if (lock && last_tg) {
        if (!rt_locked(last_tg) && n_rt_lock < P25T_RT_LOCK)
            rt_lock[n_rt_lock++] = last_tg;
        if (hold_tg == last_tg)
            hold_tg = 0;
        apply_tgs();
    }
}

/* drain the follower's events into the view's ring, and keep last_tg */
static void drain_events(void)
{
    struct sbx_p25t_event e;

    while (sbx_p25t_event(&e)) {
        if ((e.kind == SBX_P25T_EV_GRANT || e.kind == SBX_P25T_EV_CALL_START) && e.tg)
            last_tg = e.tg;
        taskENTER_CRITICAL();
        view.ev[view.ev_head % P25T_EV_N] = e;
        view.ev_head++;
        view.seq++;
        taskEXIT_CRITICAL();
    }
}

void p25t_rx_samples(const int16_t *x, int n)
{
    struct sbx_p25t_status st;
    uint32_t now = now_ms();

    if (resetup) {
        resetup = 0;
        do_setup();
    }
    serve_asks();
    p25_trunk_feed(&trunk, x, n, now);
    p25_trunk_poll(&trunk, now);
    drain_events();
    sbx_p25t_status(&st);
    if (st.state == 3 || st.state == 4)         /* on a call or in hang: the active group */
        last_tg = st.tg ? st.tg : last_tg;
    taskENTER_CRITICAL();
    view.st = st;
    view.refused = trunk.refused;
    view.lost = kit_disc_lost();
    view.samples += (uint32_t)n;
    view.last_sample_ms = now;
    view.hold_tg = hold_tg;
    view.n_lock = n_rt_lock;
    for (int i = 0; i < n_rt_lock; i++)
        view.lock[i] = rt_lock[i];
    view.seq++;
    taskEXIT_CRITICAL();
}

static const struct dv_listen listener = { "P25", lis_start, p25t_rx_samples };

/* ------------------------------------------------------------ the page / app */

void p25t_run_start(void)
{
    if (kit_disc_start())
        LOGE("no room for the discriminator's task");
}

int p25t_run_listen(int on)
{
    voc_link_listen(on ? &listener : 0);        /* set: every keying refused; 0: allowed again */
    taskENTER_CRITICAL();
    view.listening = on != 0;
    view.seq++;
    taskEXIT_CRITICAL();
    if (!on)
        resetup = 0;
    return 0;
}

void p25t_run_leaving(void)
{
    p25t_run_listen(0);
}

void p25t_run_view(struct p25t_view *v)
{
    taskENTER_CRITICAL();
    *v = view;
    taskEXIT_CRITICAL();
}

void p25t_run_summary(struct p25t_summary *s)
{
    taskENTER_CRITICAL();
    *s = summary;
    taskEXIT_CRITICAL();
}

const char *p25t_run_name(uint16_t tg)
{
    /* names[] is written by the remote task at a reload; a read here (the
     * gui task) may see a name being replaced, never out of bounds */
    for (int i = 0; i < n_names && i < P25T_NAMES; i++)
        if (names[i].tg == tg)
            return names[i].name;
    return "";
}

void p25t_run_hold(void)
{
    taskENTER_CRITICAL();
    ask.hold = 1;
    taskEXIT_CRITICAL();
}

void p25t_run_lock(void)
{
    taskENTER_CRITICAL();
    ask.lock = 1;
    taskEXIT_CRITICAL();
}

void p25t_run_clear(void)
{
    taskENTER_CRITICAL();
    ask.clear = 1;
    view.ev_head = 0;                   /* the event list, cleared here */
    memset(view.ev, 0, sizeof view.ev);
    view.seq++;
    taskEXIT_CRITICAL();
}

void p25t_run_reload(void)
{
    want_reload = 1;
}

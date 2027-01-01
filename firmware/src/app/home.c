/* DTMF home automation: see home.h */
#define LOG_TAG "home"
#include "FreeRTOS.h"
#include "task.h"
#include "dig_half.h"
#include "dtmf_det.h"
#include "fat.h"
#include "heap_room.h"
#include "home.h"
#include "home_seq.h"
#include "http_req.h"
#include "lib.h"
#include "log.h"
#include "mqtt_pkt.h"
#include "radio.h"
#include "remote.h"
#include "sd_paths.h"
#include "tcp_client.h"
#include "wifi.h"

#define RING_N      2048u               /* 128 ms of the 16 kHz feed */
#define KEEP_N      (RING_N / 2)        /* fallen behind: this much kept */
#define STACK       1024                /* words: 4 kB */
#define POLL_MS     20
#define ACT_MS      8000                /* an action's exchange, at most */
#define ACT_GRACE_MS 4000               /* ... and then this long for the Wi-Fi task to say so */
#define WAIT_NET_MS 3000                /* the TCP client another's (MENU > TOOLS > DMM's poll): waited for */
#define FREQ_TOL_HZ 1000
#define KEEPALIVE_S 30
#define TEXT_ROOM   (HOME_FILE_MAX + 512)  /* fat_load reads whole sectors; the NUL after */

struct home {
    struct home_cfg cfg;                /* the remote task writes it; under the critical section */
    struct home_status st;              /* under the critical section */
    int16_t ring[RING_N];               /* the radio task writes it */
    /* the task's own */
    struct dig_half half;
    struct dtmf_det det;
    struct home_seq seq;
    struct home_entry act;              /* the action under way */
    int act_test;
    uint32_t act_t0;
    uint32_t ticket;                    /* the action's TCP job (tcp_client.h) */
    char req[TCP_CLIENT_OUT_MAX];
};

static struct home *L;
static volatile uint32_t ring_w;
static volatile int want_on, want_test = -1;
static TaskHandle_t task;

static uint32_t now_ms(void)
{
    return xTaskGetTickCount() * portTICK_PERIOD_MS;
}

void home_sample(int16_t s)
{
    struct home *l = L;

    if (!l)
        return;
    l->ring[ring_w % RING_N] = s;
    __asm__ volatile("" ::: "memory");  /* the sample in place before the count */
    ring_w++;
}

/* ------------------------------------------------------------ the gui task */

void home_open(void)
{
    struct home *l;

    if (L)
        return;
    if (!heap_room(sizeof *l) || !(l = pvPortMalloc(sizeof *l))) {
        LOGE("no memory (%u bytes)", (unsigned)sizeof *l);
        return;
    }
    memset(l, 0, sizeof *l);
    dig_half_reset(&l->half);
    dtmf_det_init(&l->det);
    home_seq_init(&l->seq);
    l->st.open = 1;
    l->st.card = HOME_CARD_WAIT;        /* the remote task reads HOME.CSV */
    l->st.seq = 1;
    __asm__ volatile("" ::: "memory");  /* all in place before the others see it */
    L = l;
    LOGI("opened: %u bytes; heap free %u", (unsigned)sizeof *l, (unsigned)xPortGetFreeHeapSize());
}

static void home_task(void *arg);

static int start_task(void)
{
    int ok = 1;

    if (!task && (!heap_room(HEAP_TASK(STACK)) ||
                  xTaskCreate(home_task, "home", STACK, 0, tskIDLE_PRIORITY + 1, &task) != pdPASS)) {
        task = 0;
        ok = 0;
        LOGE("no room for the task (%u bytes free)", (unsigned)xPortGetFreeHeapSize());
    }
    taskENTER_CRITICAL();
    if (L->st.no_mem != !ok) {
        L->st.no_mem = !ok;
        L->st.seq++;
    }
    taskEXIT_CRITICAL();
    return ok;
}

void home_set_on(int on)
{
    if (!L)
        return;
    if (on && !start_task())
        return;
    want_on = on;
}

void home_test(int i)
{
    if (!L || !start_task())
        return;
    want_test = i;
}

void home_reload(void)
{
    if (!L)
        return;
    taskENTER_CRITICAL();
    L->st.card = HOME_CARD_WAIT;
    L->st.seq++;
    taskEXIT_CRITICAL();
}

void home_get(struct home_status *s)
{
    if (!L) {
        memset(s, 0, sizeof *s);
        return;
    }
    taskENTER_CRITICAL();
    *s = L->st;
    taskEXIT_CRITICAL();
}

int home_name(int i, char *out)
{
    int ok = 0;

    out[0] = 0;
    if (!L)
        return 0;
    taskENTER_CRITICAL();
    if (i >= 0 && i < L->cfg.n) {
        memcpy(out, L->cfg.e[i].name, HOME_NAME_MAX + 1);
        ok = 1;
    }
    taskEXIT_CRITICAL();
    return ok;
}

/* ------------------------------------------------------------ the remote task */

static void card_done(struct home *l, int card)
{
    taskENTER_CRITICAL();
    l->st.card = card;
    l->st.seq++;
    taskEXIT_CRITICAL();
}

void home_card_poll(void)
{
    struct home *l = L;
    struct home_cfg *c;
    uint32_t dir, cluster, size;
    char *text;
    int found, bad, first;

    if (!l || l->st.card != HOME_CARD_WAIT)
        return;                         /* never opened, or nothing asked: the card is not touched */
    if (!ic705_dir || sdp_file_dir(SDF_HOME, &dir)) {
        card_done(l, HOME_CARD_ERROR);
        return;
    }
    if (fat_find_in(dir, HOME_FILE, 0, &cluster, &size)) {
        LOGI("no %s on the card", HOME_FILE);
        taskENTER_CRITICAL();
        l->cfg.n = 0;
        l->cfg.pin[0] = 0;
        l->st.codes = l->st.bad = l->st.first_bad = l->st.have_pin = l->st.have_mqtt = 0;
        l->st.freq_hz = 0;
        taskEXIT_CRITICAL();
        card_done(l, HOME_CARD_MISSING);
        return;
    }
    if (size > HOME_FILE_MAX || !heap_room(TEXT_ROOM + sizeof *c) || !(text = pvPortMalloc(TEXT_ROOM))) {
        LOGW("%s: %lu bytes, too big (or no memory)", HOME_FILE, (unsigned long)size);
        card_done(l, HOME_CARD_ERROR);
        return;
    }
    c = pvPortMalloc(sizeof *c);
    if (!c || (size && fat_load(cluster, size, (uint8_t *)text, TEXT_ROOM))) {
        LOGW("%s: not read", HOME_FILE);
        if (c)
            vPortFree(c);
        vPortFree(text);
        card_done(l, HOME_CARD_ERROR);
        return;
    }
    text[size] = 0;
    found = home_cfg_parse(text, c, &bad, &first);
    taskENTER_CRITICAL();
    memcpy(&l->cfg, c, sizeof *c);
    l->st.codes = found;
    l->st.bad = bad;
    l->st.first_bad = first;
    l->st.have_pin = c->pin[0] != 0;
    l->st.have_mqtt = c->mqtt_host[0] != 0;
    l->st.freq_hz = c->freq_hz;
    taskEXIT_CRITICAL();
    if (bad)
        LOGW("%s: %d codes; %d lines skipped, the first line %d", HOME_FILE, found, bad, first);
    else
        LOGI("%s: %d codes", HOME_FILE, found);
    LOGI("PIN %s, lockout %d wrong in a row for %d min, %s, MQTT broker %s", c->pin[0] ? "set" : "NOT set",
         c->lock_n, c->lock_min, c->freq_hz ? "one frequency" : "any frequency", c->mqtt_host[0] ? "set" : "none");
    memset(text, 0, TEXT_ROOM);         /* the PIN and passwords not left in the heap */
    memset(c, 0, sizeof *c);
    vPortFree(c);
    vPortFree(text);
    card_done(l, HOME_CARD_OK);
}

/* ------------------------------------------------------------ the task */

/* "h:mm:ss " since power-on into @out */
static int stamp(char *out, int size)
{
    uint32_t s = now_ms() / 1000;

    return format(out, size, "%lu:%02lu:%02lu ", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60),
                  (unsigned long)(s % 60));
}

/* an attempt into the history (newest first) and, if @last, the last action's line */
static void note(struct home *l, int last, const char *text)
{
    char t[HOME_TEXT];
    int k = stamp(t, sizeof t);

    format(t + k, sizeof t - k, "%s", text);
    taskENTER_CRITICAL();
    memmove(l->st.hist[1], l->st.hist[0], sizeof l->st.hist[0] * (HOME_HIST - 1));
    memcpy(l->st.hist[0], t, sizeof t);
    if (last)
        format(l->st.last, sizeof l->st.last, "%s", text);
    l->st.seq++;
    taskEXIT_CRITICAL();
}

static void set_busy(struct home *l, int busy, const char *last)
{
    taskENTER_CRITICAL();
    l->st.busy = busy;
    if (last)
        format(l->st.last, sizeof l->st.last, "%s", last);
    l->st.seq++;
    taskEXIT_CRITICAL();
}

/* what the action's log line says of its target: no URL path, no password */
static void target_for_log(const struct home_entry *e, const char *broker, uint16_t port, char *out, int size)
{
    if (e->type == HOME_MQTT)
        format(out, size, "%s:%u topic %s", broker, (unsigned)port, e->target);
    else
        home_mask_url(e->target, out, size);
}

/* entry @i's action started: 1, or 0 (said why) */
static int act_start(struct home *l, int i, int test)
{
    char host[HOME_HOST_MAX + 1], user[HOME_USER_MAX + 1], pass[HOME_PASS_MAX + 1], client[HOME_CLIENT_MAX + 1];
    char t[HOME_TEXT], where[96];
    struct tcp_client_job j;
    struct home_url u;
    uint16_t port = 0;
    int ok = 0, n = -1, wifi_on;
    const char *why = 0;

    taskENTER_CRITICAL();
    if (i >= 0 && i < l->cfg.n) {
        l->act = l->cfg.e[i];
        memcpy(host, l->cfg.mqtt_host, sizeof host);
        memcpy(user, l->cfg.mqtt_user, sizeof user);
        memcpy(pass, l->cfg.mqtt_pass, sizeof pass);
        memcpy(client, l->cfg.client, sizeof client);
        port = l->cfg.mqtt_port;
        ok = 1;
    }
    taskEXIT_CRITICAL();
    if (!ok)
        return 0;
    target_for_log(&l->act, host, port, where, sizeof where);
    memset(&j, 0, sizeof j);
    j.timeout_ms = ACT_MS;
    if (l->st.busy) {
        why = "busy, not sent";
    } else if (!wifi_address(&wifi_on)) {
        why = wifi_on ? "Wi-Fi not connected" : "Wi-Fi off";
    } else if (l->act.type == HOME_MQTT) {
        if (!host[0]) {
            why = "no #mqtt line in HOME.CSV";
        } else {
            int a = mqtt_connect((uint8_t *)l->req, sizeof l->req, client, user, pass, KEEPALIVE_S), b = -1, c = -1;

            if (a > 0)
                b = mqtt_publish((uint8_t *)l->req + a, (int)sizeof l->req - a, l->act.target, l->act.payload,
                                 (int)strlen(l->act.payload), 0);
            if (b > 0)
                c = mqtt_disconnect((uint8_t *)l->req + a + b, (int)sizeof l->req - a - b);
            n = c > 0 ? a + b + c : -1;
            j.host = host;
            j.ip = home_ip_parse(host);
            j.port = port;
            j.stop_n = 4;               /* the CONNACK */
        }
    } else if (home_url_parse(l->act.target, &u)) {
        why = "not an http:// URL";
    } else {
        n = http_req_build(l->req, sizeof l->req, l->act.type == HOME_POST, u.host, u.port, u.path,
                           l->act.payload);
        j.host = u.host;
        j.ip = u.ip;
        j.port = u.port;
        j.stop_n = 64;                  /* the status line */
        j.stop_lf = 1;
    }
    memset(pass, 0, sizeof pass);
    if (!why && n < 0)
        why = "request too long";
    if (!why) {
        j.out = l->req;
        j.out_n = n;
        /* the client shared (the DMM page polls its bridge): its turn
         * waited for, a short while; the DTMF heard meanwhile is lost */
        for (int k = 0; !(l->ticket = tcp_client_start(&j)) && k < WAIT_NET_MS / POLL_MS; k++)
            vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        if (!l->ticket)
            why = "network busy, not sent";
    }
    memset(l->req, 0, sizeof l->req);   /* it may hold the broker's password */
    if (why) {
        format(t, sizeof t, "%s%s: %s", test ? "TEST " : "", l->act.name, why);
        LOGW("%s%s (%s %s): %s", test ? "TEST " : "", l->act.name, home_type_name(l->act.type), where, why);
        note(l, 1, t);
        return 0;
    }
    LOGI("%s%s (%s %s): sending", test ? "TEST " : "", l->act.name, home_type_name(l->act.type), where);
    format(t, sizeof t, "%s%s: sending", test ? "TEST " : "", l->act.name);
    l->act_test = test;
    l->act_t0 = now_ms();
    set_busy(l, 1, t);
    return 1;
}

/* the action under way: its end, when it comes */
static void act_poll(struct home *l)
{
    uint8_t in[64];
    char res[48], t[HOME_TEXT];
    int n, err, ok = 0;
    enum tcp_client_state s = tcp_client_result(l->ticket, in, sizeof in - 1, &n, &err);

    if (s == TCPC_RUNNING) {
        if (now_ms() - l->act_t0 < ACT_MS + ACT_GRACE_MS)
            return;
        tcp_client_cancel(l->ticket);   /* the Wi-Fi task never got to it */
        s = TCPC_TIMEOUT;
    }
    if (s == TCPC_DONE && l->act.type == HOME_MQTT) {
        int rc = mqtt_connack(in, n);

        ok = rc == 0;
        if (rc >= 0)
            format(res, sizeof res, "MQTT %s", ok ? "published" : mqtt_connack_name(rc));
        else
            format(res, sizeof res, "no MQTT answer");
    } else if (s == TCPC_DONE) {
        int code = http_req_status((const char *)in, n);

        ok = code >= 200 && code < 300;
        if (code > 0)
            format(res, sizeof res, "HTTP %d%s", code, ok ? " OK" : "");
        else
            format(res, sizeof res, "no HTTP answer");
    } else {
        format(res, sizeof res, "%s", tcp_client_name(s));
    }
    format(t, sizeof t, "%s%s: %s", l->act_test ? "TEST " : "", l->act.name, res);
    if (ok)
        LOGI("%s", t);
    else
        LOGW("%s (%d)", t, err);
    set_busy(l, 0, 0);
    note(l, 1, t);
}

/* a digit heard: the display, the sequencer, and what came of it */
static void digit(struct home *l, int d)
{
    char pin[HOME_PIN_MAX + 1], code[HOME_CODE_MAX + 1], t[HOME_TEXT];
    int lock_n, lock_min, pin_len, i = -1, wrong;
    enum home_seq_result r;

    taskENTER_CRITICAL();
    memcpy(pin, l->cfg.pin, sizeof pin);
    lock_n = l->cfg.lock_n;
    lock_min = l->cfg.lock_min;
    taskEXIT_CRITICAL();
    pin_len = (int)strlen(pin);
    r = home_seq_digit(&l->seq, d, now_ms(), pin, lock_n, (uint32_t)lock_min * 60000u, code);
    memset(pin, 0, sizeof pin);
    taskENTER_CRITICAL();
    {
        char *h = l->st.heard;
        int n = (int)strlen(h);

        if (n >= (int)sizeof l->st.heard - 1) {
            memmove(h, h + 1, (unsigned)n);
            n--;
        }
        h[n] = d != '*' && d != '#' && l->seq.active && l->seq.n <= pin_len ? 'x' : (char)d;
        h[n + 1] = 0;
        l->st.wrong = l->seq.wrong;
        l->st.seq++;
    }
    taskEXIT_CRITICAL();
    if (r == HS_NONE)
        return;
    wrong = l->seq.wrong;
    switch (r) {
    case HS_CODE:
        taskENTER_CRITICAL();
        i = home_cfg_find(&l->cfg, code);
        taskEXIT_CRITICAL();
        if (i < 0) {
            format(t, sizeof t, "code %s: not in HOME.CSV", code[0] ? code : "(none)");
            LOGW("heard: PIN right, %s", t);
            note(l, 0, t);
        } else {
            LOGI("heard: PIN right, code %s", code);
            act_start(l, i, 0);
        }
        break;
    case HS_BAD_PIN:
        format(t, sizeof t, "wrong PIN (%d of %d)", wrong, lock_n);
        LOGW("heard: %s", t);
        note(l, 0, t);
        break;
    case HS_LOCKED_NOW:
        format(t, sizeof t, "wrong PIN: locked %d min", lock_min);
        LOGW("heard: %s", t);
        note(l, 0, t);
        break;
    default:
        LOGW("heard: %s", home_seq_name(r));
        note(l, 0, home_seq_name(r));
        break;
    }
}

/* the feed's new samples through the detector */
static void listen(struct home *l, uint32_t *rd)
{
    uint32_t w = ring_w, r = *rd, f = l->st.freq_hz, hz = radio.hz;
    int off = f && (hz > f + FREQ_TOL_HZ || hz + FREQ_TOL_HZ < f);

    if (w - r > RING_N - 256)
        r = w - KEEP_N;                 /* fallen behind: the oldest gone */
    while (r != w) {
        int16_t y;
        int d;

        if (!dig_half_put(&l->half, l->ring[r++ % RING_N], &y))
            continue;
        d = dtmf_det_put(&l->det, y);
        if (d && !off)
            digit(l, d);                /* off #freq: not heard */
    }
    *rd = r;
    if (off != l->st.off_freq) {
        taskENTER_CRITICAL();
        l->st.off_freq = off;
        l->st.seq++;
        taskEXIT_CRITICAL();
    }
}

static void home_task(void *arg)
{
    struct home *l = L;
    uint32_t r = 0;
    int on = 0;

    (void)arg;
    LOGI("task started; heap free %u", (unsigned)xPortGetFreeHeapSize());
    for (;;) {
        uint32_t left;

        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        if (want_on != on) {
            on = want_on;
            radio_audio_use(RADIO_AUDIO_HOME, on);
            r = ring_w;                 /* from now: nothing heard before */
            dig_half_reset(&l->half);
            dtmf_det_init(&l->det);
            l->seq.active = 0;          /* an entry under way dropped; a lockout stays */
            taskENTER_CRITICAL();
            l->st.on = on;
            l->st.off_freq = 0;
            l->st.seq++;
            taskEXIT_CRITICAL();
            if (on)
                LOGI("listening for DTMF");
            else
                LOGI("off; %lu bytes of stack never used", (unsigned long)l->st.stack_free);
        }
        if (on)
            listen(l, &r);
        if (want_test >= 0) {
            int i = want_test;

            want_test = -1;
            act_start(l, i, 1);
        }
        if (l->st.busy)
            act_poll(l);
        left = home_seq_locked(&l->seq, now_ms());
        taskENTER_CRITICAL();
        l->st.locked_s = (left + 999) / 1000;
        l->st.stack_free = (uint32_t)uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t);
        taskEXIT_CRITICAL();
    }
}

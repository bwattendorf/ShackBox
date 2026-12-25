/* sleep.c: the power save bytes, the dim and sleep timers, waking,
 * the waking input dropped, never while transmitting, and which modules
 * go off on the battery and come back. Also that the sleep code has no
 * way to the transmitter (its source read for the names). */
#include <stdio.h>
#include <string.h>
#include "host.h"
#include "../app/sleep.c"

static struct input_event ev(int type, int id, int value)
{
    struct input_event e = { (uint8_t)type, (uint8_t)id, (int16_t)value, 0, 0 };

    return e;
}

static struct sleep_cfg cfg(int min, int dim_s, unsigned nap)
{
    struct sleep_cfg c = { min, dim_s, nap };

    return c;
}

static void codes(void)
{
    struct sleep_cfg c;

    sleep_cfg_load(&c, 0, 0, 0, 0, 0); /* every older file, a reset */
    CHECK_EQ(c.min, 0);
    CHECK_EQ(c.dim_s, 0);
    CHECK_EQ(c.nap, 0);
    for (int i = 0; i < SLEEP_TIMES; i++) {
        sleep_cfg_load(&c, sleep_code_of(sleep_minutes[i]), 0, 0, 0, 0);
        CHECK_EQ(c.min, sleep_minutes[i]);
        CHECK(sleep_code_of(sleep_minutes[i]) != 0);
    }
    for (int i = 0; i < SLEEP_DIMS; i++) {
        sleep_cfg_load(&c, 0, sleep_dim_code_of(sleep_dim_seconds[i]), 0, 0, 0);
        CHECK_EQ(c.dim_s, sleep_dim_seconds[i]);
    }
    /* another branch's bytes, a blank card, plain minutes: OFF */
    static const uint8_t junk[] = { 1, 2, 5, 10, 30, 0x5A, 0xFF, SLEEP_CODE_BASE, SLEEP_CODE_BASE + SLEEP_TIMES + 1,
                                    SLEEP_DIM_BASE, SLEEP_DIM_BASE + SLEEP_DIMS + 1 };
    for (unsigned i = 0; i < sizeof junk; i++) {
        sleep_cfg_load(&c, junk[i], junk[i], junk[i] == 0x5A ? 0 : junk[i], junk[i] == 0x5A ? 0 : junk[i],
                       junk[i] == 0x5A ? 0 : junk[i]);
        CHECK_EQ(c.min, 0);
        CHECK_EQ(c.dim_s, 0);
        CHECK_EQ(c.nap, 0);
    }
    CHECK_EQ(sleep_code_of(0), 0);
    CHECK_EQ(sleep_code_of(3), 0);
    CHECK_EQ(sleep_dim_code_of(20), 0);
    sleep_cfg_load(&c, 0, 0, SLEEP_SAVED_ON, 0, 0);
    CHECK_EQ(c.nap, SLEEP_R_WIFI);
    sleep_cfg_load(&c, 0, 0, 0, SLEEP_SAVED_ON, 0);
    CHECK_EQ(c.nap, SLEEP_R_BT);
    sleep_cfg_load(&c, 0, 0, sleep_nap_code_of(1), sleep_nap_code_of(1), sleep_nap_code_of(1));
    CHECK_EQ(c.nap, SLEEP_R_ALL);
    CHECK_EQ(sleep_nap_code_of(0), 0);
    /* the rows' steps: round every value, back to OFF */
    int m = 0, n = 0;
    for (int i = 0; i <= SLEEP_TIMES; i++, n++) {
        m = sleep_next_min(m);
        if (!m)
            break;
        CHECK_EQ(m, sleep_minutes[i]);
    }
    CHECK_EQ(n, SLEEP_TIMES);
    CHECK_EQ(sleep_next_min(7), 0);
    CHECK_EQ(sleep_next_dim(0), sleep_dim_seconds[0]);
    CHECK_EQ(sleep_next_dim(sleep_dim_seconds[SLEEP_DIMS - 1]), 0);
    CHECK_EQ(sleep_next_dim(16), 0);
}

static void timers(void)
{
    struct sleep s;
    struct sleep_cfg off = cfg(0, 0, 0), one = cfg(1, 0, 0), dim = cfg(0, 15, 0), both = cfg(2, 30, 0);
    uint32_t t = 5000;

    sleep_init(&s, t);
    CHECK_EQ(sleep_tick(&s, &off, 0, 0, t + 24u * 3600000u), SLEEP_AWAKE);  /* OFF: never */
    t += 24u * 3600000u;
    CHECK_EQ(sleep_tick(&s, &one, 0, 0, t + 59999), SLEEP_AWAKE);           /* counted from when set */
    CHECK_EQ(sleep_tick(&s, &one, 0, 0, t + 60000), SLEEP_ASLEEP);
    sleep_init(&s, t);
    CHECK_EQ(sleep_tick(&s, &dim, 0, 0, t + 14999), SLEEP_AWAKE);
    CHECK_EQ(sleep_tick(&s, &dim, 0, 0, t + 15000), SLEEP_DIM);
    CHECK_EQ(sleep_tick(&s, &dim, 0, 0, t + 3600000), SLEEP_DIM);          /* dim only: never asleep */
    sleep_init(&s, t);
    CHECK_EQ(sleep_tick(&s, &both, 0, 0, t + 29999), SLEEP_AWAKE);
    CHECK_EQ(sleep_tick(&s, &both, 0, 0, t + 30000), SLEEP_DIM);
    CHECK_EQ(sleep_tick(&s, &both, 0, 0, t + 119999), SLEEP_DIM);
    CHECK_EQ(sleep_tick(&s, &both, 0, 0, t + 120000), SLEEP_ASLEEP);
    /* a dim time as long as the sleep time: straight to sleep */
    struct sleep_cfg same = cfg(1, 60, 0);
    sleep_init(&s, t);
    CHECK_EQ(sleep_tick(&s, &same, 0, 0, t + 59999), SLEEP_AWAKE);
    CHECK_EQ(sleep_tick(&s, &same, 0, 0, t + 60000), SLEEP_ASLEEP);
    /* the ms counter wrapping */
    sleep_init(&s, 0xFFFFF000u);
    CHECK_EQ(sleep_tick(&s, &one, 0, 0, 0x1000u), SLEEP_AWAKE);
    CHECK_EQ(sleep_tick(&s, &one, 0, 0, 0xFFFFF000u + 60000u), SLEEP_ASLEEP);
    /* turned OFF while asleep (the console): awake */
    CHECK_EQ(sleep_tick(&s, &off, 0, 0, 0xFFFFF000u + 60001u), SLEEP_AWAKE);
}

/* the input that wakes a sleeping screen is dropped: the press, its moves,
 * its release; the next acts. A dimmed screen is readable: its input acts */
static void waking(void)
{
    struct sleep s;
    struct sleep_cfg c = cfg(1, 15, 0);
    struct input_event down = ev(INPUT_TOUCH, TOUCH_DOWN, 0), move = ev(INPUT_TOUCH, TOUCH_MOVE, 0),
                       up = ev(INPUT_TOUCH, TOUCH_UP, 0), kdown = ev(INPUT_KEY, 3, 1), kup = ev(INPUT_KEY, 3, 0),
                       dial = ev(INPUT_DIAL, 0, 2);
    uint32_t t = 1000;

    sleep_init(&s, t);
    CHECK_EQ(sleep_input(&s, &down, t + 10), 0);        /* awake: a touch is a touch */
    CHECK_EQ(sleep_input(&s, &up, t + 20), 0);
    t += 20;
    CHECK_EQ(sleep_tick(&s, &c, 0, 0, t + 60000), SLEEP_ASLEEP);
    t += 60000;
    CHECK_EQ(sleep_input(&s, &down, t + 10), 1);
    CHECK_EQ(sleep_tick(&s, &c, 0, 0, t + 20), SLEEP_AWAKE);
    CHECK_EQ(sleep_input(&s, &move, t + 30), 1);
    CHECK_EQ(sleep_input(&s, &up, t + 40), 1);
    CHECK_EQ(sleep_input(&s, &down, t + 50), 0);        /* then a touch is a touch */
    CHECK_EQ(sleep_input(&s, &up, t + 60), 0);
    t += 60;
    /* a key: its press and release dropped */
    CHECK_EQ(sleep_tick(&s, &c, 0, 0, t + 60000), SLEEP_ASLEEP);
    t += 60000;
    CHECK_EQ(sleep_input(&s, &kdown, t), 1);
    CHECK_EQ(sleep_input(&s, &kup, t + 100), 1);
    CHECK_EQ(sleep_input(&s, &kdown, t + 200), 0);
    CHECK_EQ(sleep_input(&s, &kup, t + 300), 0);
    t += 300;
    /* a dial: the first step dropped, the next acts */
    CHECK_EQ(sleep_tick(&s, &c, 0, 0, t + 60000), SLEEP_ASLEEP);
    t += 60000;
    CHECK_EQ(sleep_input(&s, &dial, t), 1);
    CHECK_EQ(sleep_input(&s, &dial, t + 1), 0);
    t += 1;
    /* the release lost: not waited for longer than SLEEP_EAT_MS */
    CHECK_EQ(sleep_tick(&s, &c, 0, 0, t + 60000), SLEEP_ASLEEP);
    t += 60000;
    CHECK_EQ(sleep_input(&s, &kdown, t), 1);
    CHECK_EQ(sleep_input(&s, &kdown, t + SLEEP_EAT_MS + 1), 0);
    t += SLEEP_EAT_MS + 1;
    /* dimmed: the touch brightens it and acts */
    CHECK_EQ(sleep_tick(&s, &c, 0, 0, t + 15000), SLEEP_DIM);
    t += 15000;
    CHECK_EQ(sleep_input(&s, &down, t), 0);
    CHECK_EQ(sleep_tick(&s, &c, 0, 0, t + 1), SLEEP_AWAKE);
    CHECK_EQ(sleep_input(&s, &up, t + 2), 0);
    /* every input counts: asleep a full time after the last */
    CHECK_EQ(sleep_tick(&s, &c, 0, 0, t + 2 + 59999), SLEEP_DIM);
    CHECK_EQ(sleep_tick(&s, &c, 0, 0, t + 2 + 60000), SLEEP_ASLEEP);
}

/* transmitting: never dim or asleep; a key-up wakes it; counted from the end */
static void transmitting(void)
{
    struct sleep s;
    struct sleep_cfg c = cfg(1, 15, 0);
    struct input_event down = ev(INPUT_TOUCH, TOUCH_DOWN, 0);
    uint32_t t = 0;

    sleep_init(&s, t);
    for (uint32_t ms = 0; ms <= 3600000u; ms += 100)
        CHECK_EQ(sleep_tick(&s, &c, 1, 0, t + ms), SLEEP_AWAKE);
    t += 3600000u;
    CHECK_EQ(sleep_tick(&s, &c, 0, 0, t + 14999), SLEEP_AWAKE);
    CHECK_EQ(sleep_tick(&s, &c, 0, 0, t + 60000), SLEEP_ASLEEP);
    t += 60000;
    CHECK_EQ(sleep_tick(&s, &c, 1, 0, t + 5), SLEEP_AWAKE);        /* PTT: awake at once */
    CHECK_EQ(sleep_input(&s, &down, t + 6), 0);                    /* lit: a touch acts */
    CHECK_EQ(sleep_tick(&s, &c, 0, 0, t + 6 + 59999), SLEEP_DIM);
    CHECK_EQ(sleep_tick(&s, &c, 0, 0, t + 6 + 60000), SLEEP_ASLEEP);
}

/* the receiver hearing something wakes it as it starts; a channel that
 * stays open (an FM squelch left open) does not hold it awake */
static void hearing(void)
{
    struct sleep s;
    struct sleep_cfg c = cfg(1, 0, 0);
    uint32_t t = 0;

    sleep_init(&s, t);
    CHECK_EQ(sleep_tick(&s, &c, 0, 0, t + 60000), SLEEP_ASLEEP);
    t += 60000;
    CHECK_EQ(sleep_tick(&s, &c, 0, 1, t + 100), SLEEP_AWAKE);      /* the squelch opens, a call */
    CHECK_EQ(sleep_tick(&s, &c, 0, 1, t + 100 + 59999), SLEEP_AWAKE);
    CHECK_EQ(sleep_tick(&s, &c, 0, 1, t + 100 + 60000), SLEEP_ASLEEP);     /* still open */
    CHECK_EQ(sleep_tick(&s, &c, 0, 0, t + 100 + 70000), SLEEP_ASLEEP);     /* closes: nothing */
    CHECK_EQ(sleep_tick(&s, &c, 0, 1, t + 100 + 80000), SLEEP_AWAKE);      /* the next opening */
    /* awake by hearing: no input to drop, the next touch acts */
    struct input_event down = ev(INPUT_TOUCH, TOUCH_DOWN, 0);
    CHECK_EQ(sleep_input(&s, &down, t + 100 + 80001), 0);
}

/* the modules: only asleep, only on the battery, only those set and on
 * and not in use; back on as it wakes or the power comes, never one the
 * operator switched off */
static void radios(void)
{
    struct sleep s;
    struct sleep_cfg c = cfg(1, 0, SLEEP_R_ALL), none = cfg(1, 0, 0);
    struct input_event down = ev(INPUT_TOUCH, TOUCH_DOWN, 0);
    unsigned off = 99, back;
    uint32_t t = 0;

    sleep_init(&s, t);
    back = sleep_radios(&s, &c, SLEEP_R_ALL, 0, 1, &off);  /* awake: nothing */
    CHECK_EQ(off, 0);
    CHECK_EQ(back, 0);
    sleep_tick(&s, &c, 0, 0, t + 60000);
    back = sleep_radios(&s, &c, SLEEP_R_ALL, 0, 0, &off);  /* asleep on external power: nothing */
    CHECK_EQ(off | back, 0);
    back = sleep_radios(&s, &none, SLEEP_R_ALL, 0, 1, &off);       /* none set: nothing */
    CHECK_EQ(off | back, 0);
    back = sleep_radios(&s, &c, SLEEP_R_ALL, SLEEP_R_BT, 1, &off); /* a headset connected */
    CHECK_EQ(off, SLEEP_R_WIFI | SLEEP_R_GPS);
    CHECK_EQ(back, 0);
    back = sleep_radios(&s, &c, SLEEP_R_ALL, SLEEP_R_BT, 1, &off); /* once each */
    CHECK_EQ(off | back, 0);
    back = sleep_radios(&s, &c, SLEEP_R_ALL, 0, 1, &off);  /* the headset gone */
    CHECK_EQ(off, SLEEP_R_BT);
    back = sleep_radios(&s, &c, SLEEP_R_ALL, 0, 0, &off);  /* external power: back */
    CHECK_EQ(off, 0);
    CHECK_EQ(back, SLEEP_R_ALL);
    back = sleep_radios(&s, &c, SLEEP_R_ALL, 0, 0, &off);
    CHECK_EQ(off | back, 0);
    back = sleep_radios(&s, &c, SLEEP_R_ALL, 0, 1, &off);  /* the battery again */
    CHECK_EQ(off, SLEEP_R_ALL);
    /* one the operator has off is never switched (on or off) */
    sleep_init(&s, t);
    sleep_tick(&s, &c, 0, 0, t + 60000);
    back = sleep_radios(&s, &c, SLEEP_R_WIFI, 0, 1, &off);
    CHECK_EQ(off, SLEEP_R_WIFI);
    sleep_input(&s, &down, t + 60001);
    sleep_tick(&s, &c, 0, 0, t + 60002);
    back = sleep_radios(&s, &c, SLEEP_R_WIFI, 0, 1, &off); /* woken: back on */
    CHECK_EQ(back, SLEEP_R_WIFI);
    CHECK_EQ(off, 0);
    sleep_tick(&s, &c, 0, 0, t + 60002 + 60000);
    back = sleep_radios(&s, &c, SLEEP_R_ALL, 0, 1, &off);
    CHECK_EQ(off, SLEEP_R_ALL);
    sleep_tick(&s, &c, 1, 0, t + 60002 + 60001);           /* a key-up wakes it */
    back = sleep_radios(&s, &c, SLEEP_R_WIFI | SLEEP_R_BT, 0, 1, &off);    /* GPS switched off meanwhile */
    CHECK_EQ(back, SLEEP_R_WIFI | SLEEP_R_BT);
    CHECK_EQ(off, 0);
    back = sleep_radios(&s, &c, SLEEP_R_ALL, 0, 1, &off);  /* and not later either */
    CHECK_EQ(off | back, 0);
    /* the setting turned OFF while one is off: back */
    sleep_tick(&s, &c, 0, 0, t + 60002 + 60001 + 60000);
    sleep_radios(&s, &c, SLEEP_R_ALL, 0, 1, &off);
    CHECK_EQ(off, SLEEP_R_ALL);
    struct sleep_cfg gps_only = cfg(1, 0, SLEEP_R_GPS);
    back = sleep_radios(&s, &gps_only, SLEEP_R_ALL, 0, 1, &off);
    CHECK_EQ(back, SLEEP_R_WIFI | SLEEP_R_BT);
    CHECK_EQ(off, 0);
}

/* @path's text into @buf; its length, 0 if not read */
static size_t read_source(const char *path, char *buf, size_t size)
{
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(buf, 1, size - 1, f) : 0;

    if (f)
        fclose(f);
    buf[n] = 0;
    return n;
}

/* names on the way to the transmitter, its power or Transmit: none may
 * appear in the sleep code (comments included, so none is called by a
 * macro either) */
static const char *const tx_names[] = {
    "tx_guard", "gen_tx", "radio_tx_force", "radio_tx_check", "radio_tx_freq", "radio_key", "radio_ptt",
    "radio_want", "radio_request", "radio_set", "radio_tune", "radio_net", "tx_enable", "tx_max", "max_pct",
    "web_ptt", "_tx_start", "_tx_send", "_tx_beacon", "_tx_cmd", "usb_tx", "play_tx", "txfreq", "ptt_route",
    "sublink", "dsp_", "rx_dsp", "power_off", "settings_hw",
};

static void no_transmit_path(const char *path, int len_min)
{
    static char src[256 * 1024];
    size_t n = read_source(path, src, sizeof src);

    CHECK((int)n > len_min);            /* read: the check means something */
    for (unsigned i = 0; i < sizeof tx_names / sizeof tx_names[0]; i++)
        if (strstr(src, tx_names[i])) {
            printf("%s has \"%s\"\n", path, tx_names[i]);
            CHECK(0);
        }
}

/* The clock the whole firmware keeps time with (board/rza1.h ticks():
 * the 3-minute transmit time-out, the squelch, the log) is the CPU's cycle
 * counter, which STOPS while the core waits in WFI. With a WFI in the idle
 * hook that clock ran at about a quarter of its speed [HW, 2026-12-24: 44 s
 * between two key-ups were 11 s in the log]. So: no idle wait as long as
 * ticks() reads the cycle counter (c9, c13, 0). Read from the sources, as
 * both only run on the radio. */
static int source_has(const char *path, const char *what, const char *after)
{
    static char src[64 * 1024];
    const char *p;

    CHECK(read_source(path, src, sizeof src) > 500);
    p = strstr(src, after);
    return p && strstr(p, what) != 0;
}

static void idle_keeps_the_clock(void)
{
    int stops = source_has("../../board/rza1.h", "p15, 0, %0, c9, c13, 0", "uint32_t ticks(void)");
    int hook = source_has("../../rtos/FreeRTOSConfig.h", "1", "#define configUSE_IDLE_HOOK") &&
               source_has("../../rtos/hooks.c", "wfi\"", "void vApplicationIdleHook(void)");

    CHECK_EQ(stops && hook, 0);
}

int main(void)
{
    idle_keeps_the_clock();
    codes();
    timers();
    waking();
    transmitting();
    hearing();
    radios();
    no_transmit_path("../../app/sleep.c", 1000);
    no_transmit_path("../../app/sleep.h", 1000);
    no_transmit_path("../../app/sleep_run.c", 1000);    /* the glue: reads radio_tx.on, keys nothing */
    no_transmit_path("../../app/sleep_run.h", 500);
    return check_done("test_sleep");
}

/* remote/console.c's "log all" over the real log (lib/log.c), the ring
 * wrapped, while other tasks keep writing lines: the answer is the log as
 * it was when asked (every line kept then, oldest first) and it ends, even
 * on a link slower than the lines come. The USB port is test_console.c's
 * model: a 4 KB queue (usb.c's TX_SIZE) the host empties at a set rate. */
#include <stdio.h>
#include "host.h"
#include "../lib/log.c"
#include "../remote/console.c"

/* remote/guard.c (upstream's ee4b374): the radio receiving here; the
 * refusal while it transmits is test_guard's */
int remote_may_leave(const char *what)
{
    (void)what;
    return 1;
}

/* ------------------------------------------------- the host on the port */

static uint32_t rate;                   /* bytes a second the host reads */
static uint32_t pending, last_poll;
static uint64_t credit;
static char got[512 * 1024];            /* what the host has read */
static uint32_t got_n;
static char queue[4096];
static uint32_t q_tail;
static const char *input;
static uint32_t input_set, input_delay; /* typed @input_delay ticks after run() starts */

/* the other tasks: a line every @every ticks while the console works,
 * until @until (so that a test of a "log all" that would never end, ends) */
static uint32_t every, last_line, until, after_n;
static unsigned phase;                  /* which command they are written during */

enum usb_state usb_state(void)
{
    return USB_OPEN;
}

int usb_read(uint8_t *buf, int max)
{
    int n = 0;

    if (host_ticks - input_set < input_delay)
        return 0;                       /* not typed yet */
    while (input && *input && n < max)
        buf[n++] = (uint8_t)*input++;
    return n;
}

int usb_write(const void *buf, int n)
{
    const char *p = buf;
    int i = 0;

    while (i < n && pending < sizeof queue)
        queue[(q_tail + pending++) % sizeof queue] = p[i++];
    return i;
}

static void others(void)
{
    while (every && host_ticks - last_line >= every && (int32_t)(until - host_ticks) > 0) {
        last_line += every;
        LOGI("after %u, during %u: a line another task wrote meanwhile", (unsigned)after_n++,
             phase);
    }
}

void usb_poll(void)
{
    uint32_t now = host_ticks;

    credit += (uint64_t)(now - last_poll) * rate;
    last_poll = now;
    while (credit >= TICKS_PER_SEC && pending) {
        credit -= TICKS_PER_SEC;
        if (got_n < sizeof got - 1)
            got[got_n++] = queue[q_tail];
        q_tail = (q_tail + 1) % sizeof queue;
        pending--;
    }
    if (!pending)
        credit = 0;
    got[got_n] = 0;
    others();
}

static struct usb_stats stats;
const struct usb_stats *usb_stats(void) { return &stats; }

/* the rest console.c links, unused here */
int fat_dir(uint32_t dir, void (*fn)(const char *name, uint32_t size, int is_dir, void *ctx),
            void *ctx) { return 0; }
int card_open(void) { return -1; }
void start_boot(const char *why) {}
int transfer_busy(void) { return 0; }
void transfer_poll(void) {}
void transfer_cancel(void) {}
#define UNUSED_CMD(name) int name(int argc, char **argv) { return CMD_OK; }
UNUSED_CMD(cmd_put) UNUSED_CMD(cmd_rm) UNUSED_CMD(cmd_load) UNUSED_CMD(cmd_shot) UNUSED_CMD(cmd_get)
UNUSED_CMD(cmd_md) UNUSED_CMD(cmd_mw) UNUSED_CMD(cmd_go) UNUSED_CMD(cmd_dsp)
UNUSED_CMD(cmd_fpga) UNUSED_CMD(cmd_fm) UNUSED_CMD(cmd_tx) UNUSED_CMD(cmd_bt)
UNUSED_CMD(cmd_gps) UNUSED_CMD(cmd_scope) UNUSED_CMD(cmd_rxcheck)

static const struct remote_config config = { .banner = "test" };

/* the remote task's rounds (rtos/remote_task.c), a millisecond each, until
 * the input is used and the host has read all, within @ms (of the host's
 * time: a command inside one round may take longer): 1 if so */
static int run(const char *line, uint32_t ms)
{
    uint32_t t0 = host_ticks;

    input = line;
    input_set = t0;
    while (host_ticks - t0 < ms * TICKS_PER_MS) {
        if (!(input && *input) && !pending)
            return 1;
        remote_poll();
        host_ticks += TICKS_PER_MS;     /* vTaskDelay(1) */
        usb_poll();
    }
    return 0;
}

static int count(const char *s)
{
    int n = 0, k = (int)strlen(s);

    for (uint32_t i = 0; i + k <= got_n; i++)
        if (!memcmp(got + i, s, k))
            n++;
    return n;
}

/* where @s first is in @text, or 0 */
static const char *find_text(const char *text, const char *s)
{
    int k = (int)strlen(s);

    for (; *text; text++)
        if (!memcmp(text, s, k))
            return text;
    return 0;
}

/* the number after "before " at @p, @p moved past it */
static unsigned before_n(const char **p)
{
    unsigned n = 0;

    for (*p += 7; **p >= '0' && **p <= '9'; (*p)++)
        n = n * 10 + (unsigned)(**p - '0');
    return n;
}

/* the "before N" lines in the answer: N rises by one from @first to
 * @last; 1 if so */
static int in_order(unsigned first, unsigned last)
{
    unsigned want = first;
    const char *p = got;

    while ((p = find_text(p, "before ")) != 0)
        if (before_n(&p) != want++)
            return 0;
    return want == last + 1;
}

#define BEFORE 2000                     /* the ring over two and a half times */

int main(void)
{
    char s[256];
    const char *p = s;
    uint32_t at;
    unsigned first;

    log_init(1);
    remote_init(&config);
    rate = 1000000;
    last_poll = host_ticks;
    CHECK(run("\r", 1000));             /* the session: the banner, the log so far */
    CHECK(run("log off\r", 1000));
    for (int i = 0; i < BEFORE; i++)
        LOGI("before %d: the ring filled over and over, as on the radio by now", i);
    CHECK(log_head() > 2 * LOG_SIZE);
    at = log_oldest();
    log_read_line(&at, s, sizeof s);
    CHECK((p = find_text(s, "before ")) != 0);
    first = p ? before_n(&p) : 0;

    /* the host reads at USB speed, a line from elsewhere every 2 ms: the
     * answer is the log when asked, every line kept then, none after */
    every = 2 * TICKS_PER_MS, last_line = host_ticks, until = host_ticks + 300 * TICKS_PER_SEC;
    phase = 1;
    got_n = 0;
    CHECK(run("log all\r", 60000));
    CHECK_EQ(count("log all\r\n"), 1);
    CHECK(in_order(first, BEFORE - 1));
    CHECK_EQ(count("during 1"), 0);
    CHECK_EQ(count(PROMPT), 1);

    /* a slow link (a Wi-Fi console, 2 KB/s) and lines coming faster than
     * it takes them (some 4 KB/s, for the next five minutes): the answer
     * still ends, in the 16 s its 32 KB take, with the prompt, and holds
     * nothing written after it was asked */
    rate = 2000;
    every = 15 * TICKS_PER_MS, last_line = host_ticks, until = host_ticks + 300 * TICKS_PER_SEC;
    phase = 2;
    got_n = 0;
    CHECK(run("log all\r", 30000));
    CHECK_EQ(count(PROMPT), 1);
    CHECK_EQ(count("during 2"), 0);

    /* "log" alone then goes on from there: only the lines since */
    every = 0;
    rate = 1000000;
    until = host_ticks;
    run("", 600000);
    LOGI("one more");
    got_n = 0;
    CHECK(run("log\r", 60000));
    CHECK_EQ(count("one more"), 1);
    CHECK_EQ(count("before "), 0);

    /* "log on" (every session starts so) on that slow link, lines still
     * coming faster than it takes them, and a command typed a second
     * later: answered within seconds, not when the lines stop (Fix
     * 2026-12-22: follow_log read up to the log's moving end, so it never
     * returned and nothing typed was read) */
    rate = 2000;
    CHECK(run("log on\r", 1000));
    every = 15 * TICKS_PER_MS, last_line = host_ticks, until = host_ticks + 300 * TICKS_PER_SEC;
    phase = 3;
    got_n = 0;
    input_delay = TICKS_PER_SEC;
    {
        uint32_t t0 = host_ticks;

        /* each remote task round ends: run() stops after 5 s, the
         * answer is there by then (it would have come only after the
         * five minutes of lines, in one round that long) */
        run("echo typed while following\r", 5000);
        CHECK(host_ticks - t0 < 10 * TICKS_PER_SEC);
        CHECK(count("\ntyped while following\r\n") == 1);
    }
    input_delay = 0;
    return check_done("test_log_all");
}

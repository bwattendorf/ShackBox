/* remote/console.c's say() on a link whose host reads slowly or not at
 * all, as the remote task runs it: the watchdog (rtos/watchdog.c) is fed
 * once a round, and must not go WATCHDOG_SECONDS without a feed while one
 * long answer (the console's "eeprom ADDR 4096": 256 lines, some 13 KB)
 * goes out. The USB port is a model: a 4 KB queue (as usb.c's) that the
 * host empties at a set rate, or not at all. */
#include <stdio.h>
#include "host.h"
#include "../remote/console.c"

/* remote/guard.c (upstream's ee4b374): the radio receiving here; the
 * refusal while it transmits is test_guard's */
int remote_may_leave(const char *what)
{
    (void)what;
    return 1;
}
#include "watchdog.h"

/* ------------------------------------------------- the host on the port */

static int port_open = 1;
static uint32_t rate;                   /* bytes a second the host reads; 0: none */
static uint32_t stop_from, stop_to;     /* a pause in its reading (host ticks) */
static uint32_t pending, last_poll;
static uint64_t credit;
static char got[64 * 1024];             /* what the host has read */
static uint32_t got_n, queued_n;
static char queue[4096];                /* usb.c's TX_SIZE */
static uint32_t q_tail;
static const char *input;

static void host_reset(uint32_t bytes_per_s)
{
    rate = bytes_per_s;
    stop_from = stop_to = 0;
    pending = q_tail = got_n = queued_n = 0;
    credit = 0;
    last_poll = host_ticks;
}

enum usb_state usb_state(void)
{
    return port_open ? USB_OPEN : USB_CONFIGURED;
}

int usb_read(uint8_t *buf, int max)
{
    int n = 0;

    while (input && *input && n < max)
        buf[n++] = (uint8_t)*input++;
    return n;
}

int usb_write(const void *buf, int n)
{
    const char *p = buf;
    int i = 0;

    while (i < n && pending < sizeof queue) {
        queue[(q_tail + pending++) % sizeof queue] = p[i++];
        queued_n++;
    }
    return i;
}

void usb_poll(void)
{
    uint32_t now = host_ticks;
    int reading = rate && !(now >= stop_from && now < stop_to);

    if (reading)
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
        credit = 0;                     /* nothing to read: no credit kept */
    got[got_n] = 0;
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
void log_tick(void) {}
int log_read_line(uint32_t *from, char *out, int max) { return 0; }
uint32_t log_head(void) { return 0; }
uint32_t log_oldest(void) { return 0; }
enum log_level log_line_level(const char *line) { return LOG_INFO; }
#define UNUSED_CMD(name) int name(int argc, char **argv) { return CMD_OK; }
UNUSED_CMD(cmd_put) UNUSED_CMD(cmd_rm) UNUSED_CMD(cmd_load) UNUSED_CMD(cmd_shot) UNUSED_CMD(cmd_get)
UNUSED_CMD(cmd_md) UNUSED_CMD(cmd_mw) UNUSED_CMD(cmd_go) UNUSED_CMD(cmd_dsp)
UNUSED_CMD(cmd_fpga) UNUSED_CMD(cmd_fm) UNUSED_CMD(cmd_tx) UNUSED_CMD(cmd_bt)
UNUSED_CMD(cmd_gps) UNUSED_CMD(cmd_scope) UNUSED_CMD(cmd_rxcheck)

/* ------------------------------------------------------- the watchdog */

static uint32_t fed_at, worst;

void watchdog_feed(void)
{
    uint32_t gap = host_ticks - fed_at;

    if (gap > worst)
        worst = gap;
    fed_at = host_ticks;
}

/* the remote task's rounds (rtos/remote_task.c) until the input is used
 * and the queue is empty or the host is not reading it */
static void run(const char *line)
{
    input = line;
    fed_at = host_ticks, worst = 0;
    for (int i = 0; i < 100000 && ((input && *input) || (pending && rate)); i++) {
        watchdog_feed();
        remote_poll();
        host_ticks += TICKS_PER_MS;     /* vTaskDelay(1) */
    }
    watchdog_feed();
}

/* --------------------------------------------- "eeprom ADDR 4096" alike */

/* as cmd_eeprom (rtos/remote_task.c): a line a 16 bytes, a say() each */
static int cmd_dump(int argc, char **argv)
{
    for (uint32_t i = 0; i < 4096; i += 16) {
        say("%05lx:", (unsigned long)i);
        for (int j = 0; j < 16; j++)
            say(" %02x", (unsigned)((i + j) & 0xFF));
        say("\n");
    }
    return CMD_OK;
}

/* "args ...": what a command is handed in every slot it may read, its
 * words and those after them, up to MAX_ARGS (a NULL slot as "(null)") */
static int args_argc;
static char args_seen[MAX_ARGS + 1][8];

static int cmd_args(int argc, char **argv)
{
    args_argc = argc;
    for (int i = 0; i <= MAX_ARGS; i++)
        format(args_seen[i], sizeof args_seen[i], "%s", argv[i] ? argv[i] : "(null)");
    return CMD_OK;
}

static const struct remote_command commands[] = {
    { "dump", "", 0, "4096 bytes in hex", cmd_dump },
    { "args", "[WORD...]", 0, "the words it was handed", cmd_args },
};
static const struct remote_config config = {
    .banner = "test", .commands = commands, .n_commands = 2,
};

/* the stack below main's frame zeroed, where run_line's argv will be: an
 * unset slot reads as NULL rather than whatever was there */
static void __attribute__((noinline)) stack_zeroed(void)
{
    char *volatile p[1024];

    for (int i = 0; i < 1024; i++)
        p[i] = 0;
    (void)p[0];
}

/* "args" with @line's words: @argc of them, then "" in every slot */
static void args_check(const char *line, int argc, const char *const *words)
{
    for (int i = 0; i <= MAX_ARGS; i++)
        format(args_seen[i], sizeof args_seen[i], "unset");
    args_argc = -1;
    stack_zeroed();
    run(line);
    CHECK_EQ(args_argc, argc);
    for (int i = 0; i <= MAX_ARGS; i++)
        CHECK_STR(args_seen[i], i < argc ? words[i] : "");
}

static char want[16 * 1024];

static int dump_text(char *out)
{
    int n = 0;

    for (uint32_t i = 0; i < 4096; i += 16) {
        n += format(out + n, 32, "%05lx:", (unsigned long)i);
        for (int j = 0; j < 16; j++)
            n += format(out + n, 8, " %02x", (unsigned)((i + j) & 0xFF));
        n += format(out + n, 4, "\r\n");
    }
    return n;
}

static int got_has(const char *s)
{
    int n = (int)strlen(s);

    for (uint32_t i = 0; i + n <= got_n; i++)
        if (!memcmp(got + i, s, n))
            return 1;
    return 0;
}

/* a network client that takes @net_room more bytes */
static int net_room, net_waits;
static unsigned net_session(void) { return 1; }
static int net_read(void *p, int n) { return 0; }
static int net_write(const void *p, int n)
{
    n = n < net_room ? n : net_room;
    net_room -= n;
    return n;
}
static void net_wait(void)
{
    net_waits++;
    host_ticks += TICKS_PER_MS;
}

#define LIMIT ((uint32_t)WATCHDOG_SECONDS * TICKS_PER_SEC)

int main(void)
{
    int n = dump_text(want);

    remote_init(&config);
    host_reset(100000);
    run("\r");                          /* the session: banner and prompt */

    /* a host that reads at USB speed: all of it, the watchdog fed */
    host_reset(100000);
    run("dump\r");
    CHECK(got_has(want));
    CHECK_EQ(got_n, 6 + n + 7);         /* "dump\r\n", the answer, the prompt */
    CHECK(worst < LIMIT);

    /* a slow link, still reading (1 KB/s, a Wi-Fi console at its worst):
     * the answer takes 13 s, all of it arrives, and the remote task is
     * seen alive all along (the host takes what it says) */
    host_reset(1000);
    run("dump\r");
    CHECK(got_has(want));
    CHECK(worst < LIMIT);
    if (worst >= LIMIT)
        printf("  slow link: %u ms without a feed\n", (unsigned)(worst / TICKS_PER_MS));

    /* a pause shorter than say()'s half second: nothing lost */
    host_reset(100000);
    stop_from = host_ticks + 20 * TICKS_PER_MS, stop_to = stop_from + 300 * TICKS_PER_MS;
    run("dump\r");
    CHECK(got_has(want));

    /* the port open, the host not reading: the command ends at once after
     * one half second's wait, not 0.5 s for each of its 4608 say()s (some
     * 38 minutes, and the watchdog's "hung: no remote task" after 5 s) */
    host_reset(0);
    run("dump\r");
    CHECK(worst < LIMIT);
    CHECK(worst < TICKS_PER_SEC);
    if (worst >= LIMIT)
        printf("  stalled host: %u ms without a feed\n", (unsigned)(worst / TICKS_PER_MS));
    CHECK_EQ(queued_n, sizeof queue);   /* what fitted went in; the rest dropped */

    /* the host back: the next command's answer goes out whole */
    rate = 100000;
    last_poll = host_ticks;
    run("");                            /* the queue emptied */
    got_n = 0;
    run("echo back\r");
    CHECK(got_has("echo back\r\nback\r\nic705> "));

    /* a fault with a network client whose buffer is full: recover_main()
     * (rtos/watchdog.c) says why with the tick stopped, so nothing may wait
     * there for the Wi-Fi task; what fits goes out */
    {
        static const struct remote_link net = { net_session, net_read, net_write, net_wait };
        struct link *usb = cur;

        remote_add_link(&net);
        cur = &links[1];
        CHECK(cur->ops == &net);
        net_room = 5;
        say("APP.BIN stopped: %s\n", "one");
        CHECK(net_waits > 0);           /* an ordinary moment: it waits */
        cur->stalled = 0;
        net_waits = 0;
        net_room = 5;
        remote_no_wait();
        say("APP.BIN stopped: %s\n", "two");
        CHECK_EQ(net_waits, 0);
        /* nor written to: a browser's link wakes the Wi-Fi task, a call of
         * the kernel that the watchdog's interrupt may not make (#252) */
        CHECK_EQ(net_room, 5);
        CHECK(cur == usb);
        /* the USB port is polled, not waited for: all of it, as before */
        cur = usb;
        host_reset(100000);
        say("%s", "a line for the cable\n");
        for (int i = 0; i < 1000 && pending; i++, host_ticks += TICKS_PER_MS)
            usb_poll();
        CHECK(got_has("a line for the cable"));
        no_wait = 0;
        links[1].ops = 0;
    }

    /* a command given no words, or fewer than it might read, finds "" in
     * every slot after them, never an unset pointer: a bare "tx" read its
     * argv[0] and stopped APP.BIN (a data abort in same_text) */
    {
        static const char *const words[MAX_ARGS] = { "a", "b", "c", "d", "e", "f" };

        args_check("args\r", 0, words);
        args_check("args a\r", 1, words);
        args_check("args a b c\r", 3, words);
        args_check("args a b c d e f\r", MAX_ARGS, words);     /* argv[argc] too */
        args_check("args a b c d e f g h\r", MAX_ARGS, words); /* the rest dropped */
    }

    /* "help" and a "usage:" line show a command's arguments, and help what
     * it does, whole and each on a line of its own: help showed the first
     * 63 characters of "name args", and say() keeps 159 of a line, so
     * "tx"'s "region [..]" was in neither, and a long row ran into the
     * next without a line end */
    {
        const struct remote_command *rows[2] = { common, commands };
        int n_rows[2] = { N_COMMON, 2 }, usages = 0, longest = 0;

        host_reset(100000);
        run("help\r");
        for (int t = 0; t < 2; t++)
            for (int i = 0; i < n_rows[t]; i++) {
                const struct remote_command *c = &rows[t][i];
                int n = format(want, sizeof want, "\r\n%s%s%s", c->name, c->args[0] ? " " : "", c->args);

                while (n - 2 < HELP_WIDTH)                  /* the column, after a short one */
                    want[n++] = ' ';
                n += format(want + n, sizeof want - n, " %s\r\n", c->what);
                CHECK(n < (int)sizeof want);
                CHECK(got_has(want));
                if (!got_has(want))
                    printf("  help: the row of \"%s\" is not whole\n", c->name);
                if (n > longest)
                    longest = n;
            }
        CHECK(longest > 160 + 4);               /* a row longer than say() keeps was among them */
        for (int i = 0; i < N_COMMON; i++) {
            const struct remote_command *c = &common[i];
            char line[16];

            if (!c->min_args)
                continue;                       /* with no words it would run */
            format(line, sizeof line, "%s\r", c->name);
            host_reset(100000);
            run(line);
            format(want, sizeof want, "\r\nusage: %s %s\r\nic705> ", c->name, c->args);
            CHECK(got_has(want));
            if (!got_has(want))
                printf("  usage: the line of \"%s\" is not whole\n", c->name);
            usages += strlen(want) > 160 + 9;   /* longer than say() keeps, the prompt not counted */
        }
        CHECK(usages > 0);
    }
    return check_done("test_console");
}

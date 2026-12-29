/* lib/ui_inject.c: the console's and the web page's inputs as the panel's,
 * shared by APP.BIN and the card apps (the kit): the ring, the names, the
 * words "touch X Y [MS]", "key NAME", "dial NAME STEPS" and the web
 * page's lines; what is not one puts nothing. */
#include "rtos.h"                       /* vTaskDelay: the tick count moved on */
#include "../lib/ui_inject.c"
#include "../drivers/keys.c"
#include "../drivers/dials.c"

const struct sublink_stats *sublink_stats(void) { static struct sublink_stats st; return &st; }
const uint8_t *sublink_regs(void)
{
    static uint8_t r[SUBLINK_REGS];

    return r;
}

unsigned adc_read(int ch)
{
    return 1023;
}

/* as remote/console.c's (the test links no console) */
int same_text(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return 0;
    return *a == *b;
}

uint32_t parse_number(const char *s, int base, int *ok)
{
    uint32_t v = 0;
    int n = 0;

    for (; *s; s++, n++) {
        int d = *s >= '0' && *s <= '9' ? *s - '0' : 99;

        if (d >= base || n >= 9) {
            *ok = 0;
            return 0;
        }
        v = v * base + d;
    }
    *ok = n > 0;
    return v;
}

/* @line cut into words, then ui_inject_cmd */
static int words(const char *line)
{
    static char buf[80];
    char *argv[8];
    int argc = 0;

    format(buf, sizeof buf, "%s", line);
    for (char *p = buf; *p && argc < 8; ) {
        while (*p == ' ')
            *p++ = 0;
        if (!*p)
            break;
        argv[argc++] = p;
        while (*p && *p != ' ')
            p++;
    }
    return ui_inject_cmd(argc, argv);
}

static int web(const char *line)
{
    static char buf[80];

    format(buf, sizeof buf, "%s", line);
    return ui_remote_input(buf);
}

static int pending(void)
{
    struct input_event e;
    int n = 0;

    while (ui_inject_get(&e))
        n++;
    return n;
}

int main(void)
{
    struct input_event e;

    /* nothing waiting at first */
    CHECK(!ui_inject_get(&e));

    /* names: case ignored, '_' for a space, whole words only */
    CHECK(ui_inject_same_name("main", "MAIN"));
    CHECK(ui_inject_same_name("MULTI_push", "MULTI PUSH"));
    CHECK(!ui_inject_same_name("MAI", "MAIN"));
    CHECK(!ui_inject_same_name("MAINS", "MAIN"));
    CHECK(!ui_inject_same_name("MULTI PUSH", "MULTI_PUSH"));    /* '_' typed for a space, not the other way */

    /* a touch: down then up at the place, held as long as asked */
    CHECK(words("touch 100 50"));
    CHECK(ui_inject_get(&e));
    CHECK_EQ(e.type, INPUT_TOUCH);
    CHECK_EQ(e.id, TOUCH_DOWN);
    CHECK_EQ(e.x, 100);
    CHECK_EQ(e.y, 50);
    CHECK(ui_inject_get(&e));
    CHECK_EQ(e.type, INPUT_TOUCH);
    CHECK_EQ(e.id, TOUCH_UP);
    CHECK_EQ(e.x, 100);
    CHECK(!ui_inject_get(&e));
    {
        TickType_t t0 = host_rtos_ticks;

        CHECK(words("touch 1 1 300"));
        CHECK_EQ(host_rtos_ticks - t0, 300);            /* held: the task waited that long between */
        CHECK_EQ(pending(), 2);
    }
    {
        TickType_t t0 = host_rtos_ticks;

        CHECK(words("key MULTI_push 1200"));            /* a key held; not from the web page */
        CHECK_EQ(host_rtos_ticks - t0, 1200);
        CHECK_EQ(pending(), 2);
        CHECK(!words("key MULTI_push 5001"));
        CHECK(!words("key MULTI_push x"));
        CHECK(!web("key MULTI_push 1200"));
    }
    /* off the screen, too long a hold, not numbers, wrong counts: nothing */
    CHECK(!words("touch 480 10"));
    CHECK(!words("touch 10 272"));
    CHECK(!words("touch 10 10 5001"));
    CHECK(!words("touch x 10"));
    CHECK(!words("touch 10"));
    CHECK(!words("touch 1 2 3 4"));
    CHECK_EQ(pending(), 0);

    /* a key: down then up, by its name in keys.c */
    for (int k = KEY_NONE + 1; k < KEY_COUNT; k++) {
        char line[40];

        format(line, sizeof line, "key %s", key_name(k));
        for (char *p = line; *p; p++)
            if (*p == ' ' && p > line + 3)
                *p = '_';
        CHECK(words(line));
        CHECK(ui_inject_get(&e));
        CHECK_EQ(e.type, INPUT_KEY);
        CHECK_EQ(e.id, k);
        CHECK_EQ(e.value, 1);
        CHECK(ui_inject_get(&e));
        CHECK_EQ(e.id, k);
        CHECK_EQ(e.value, 0);
    }
    CHECK(!words("key NOSUCHKEY"));
    CHECK(!words("key"));
    CHECK_EQ(pending(), 0);

    /* a dial: its steps, either way */
    CHECK(words("dial MAIN 4"));
    CHECK(ui_inject_get(&e));
    CHECK_EQ(e.type, INPUT_DIAL);
    CHECK_EQ(e.id, DIAL_MAIN);
    CHECK_EQ(e.value, 4);
    CHECK(words("dial multi -3"));
    CHECK(ui_inject_get(&e));
    CHECK_EQ(e.id, DIAL_MULTI);
    CHECK_EQ(e.value, -3);
    CHECK(!words("dial MAIN x"));
    CHECK(!words("dial NODIAL 1"));
    CHECK(!words("dial MAIN"));
    CHECK(!words("open MENU"));                         /* not an input */
    CHECK_EQ(pending(), 0);

    /* the ring: UI_INJECT_N waiting at most, the rest dropped, the order kept */
    for (int i = 0; i < UI_INJECT_N + 5; i++)
        ui_inject_put(INPUT_DIAL, DIAL_MAIN, i + 1, 0, 0);
    for (int i = 0; i < UI_INJECT_N; i++) {
        CHECK(ui_inject_get(&e));
        CHECK_EQ(e.value, i + 1);
    }
    CHECK(!ui_inject_get(&e));
    /* and it goes on after wrapping */
    for (int round = 0; round < 3 * UI_INJECT_N; round++) {
        ui_inject_put(INPUT_KEY, KEY_MENU, round, 0, 0);
        CHECK(ui_inject_get(&e));
        CHECK_EQ(e.value, round);
    }

    /* the web page: the touch as it goes, keys and dials as the console's */
    CHECK(web("touch down 10 20"));
    CHECK(web("touch move 11 21"));
    CHECK(web("touch up 12 22"));
    CHECK(ui_inject_get(&e));
    CHECK_EQ(e.id, TOUCH_DOWN);
    CHECK(ui_inject_get(&e));
    CHECK_EQ(e.id, TOUCH_MOVE);
    CHECK_EQ(e.x, 11);
    CHECK(ui_inject_get(&e));
    CHECK_EQ(e.id, TOUCH_UP);
    CHECK_EQ(e.y, 22);
    CHECK(web("key MENU"));
    CHECK_EQ(pending(), 2);
    CHECK(web("dial AF 2"));
    CHECK_EQ(pending(), 1);
    CHECK(!web("touch hold 1 1"));
    CHECK(!web("touch down 999 1"));
    CHECK(!web("ptt on"));
    CHECK(!web(""));
    CHECK_EQ(pending(), 0);
    return check_done("test_ui_inject");
}

/* apps/kit/kit_ui.c: the console's "ui" in a card app. "ui page" names the
 * app's page or view, "ui touch|key|dial" put inputs as APP.BIN's do (the
 * same lib/ui_inject.c), "ui open" goes to the app's views or answers
 * "MENU" when it has none, anything else "ui: in app NAME" and never
 * "unknown command" (which the self-test reads as a crashed APP.BIN).
 * Built twice: an app with views (page_name, ui_open) and, with
 * KIT_UI_PLAIN, one with neither. */
#include "rtos.h"
#include "lib.h"
#include "../lib/ui_inject.c"
#include "../drivers/keys.c"
#include "../drivers/dials.c"
#include "../apps/kit/kit_ui.c"

const struct sublink_stats *sublink_stats(void)
{
    static struct sublink_stats st;

    return &st;
}

const uint8_t *sublink_regs(void)
{
    static uint8_t r[SUBLINK_REGS];

    return r;
}

unsigned adc_read(int ch)
{
    return 1023;
}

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

/* the app: a view word the gui task would keep, the views asked */
static int opens;

#ifndef KIT_UI_PLAIN
static const char *view = "";
static char asked[40];

static const char *page_name(void)
{
    return view;
}

static int ui_open(const char *name)
{
    opens++;
    if (!name[0]) {
        say("MAP, LOOKUP\n");
        return 1;
    }
    if (strcmp(name, "MAP") && strcmp(name, "LOOKUP"))
        return 0;
    format(asked, sizeof asked, "%s", name);
    return 1;
}
#endif

const struct app_def app_def = {
    .name = "TESTAPP",
#ifndef KIT_UI_PLAIN
    .page_name = page_name,
    .ui_open = ui_open,
#endif
};

/* "ui WORDS": its answer */
static const char *ui(const char *line, int *r)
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
    host_text_clear();
    *r = kit_ui_cmd(argc, argv);
    return host_text;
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
    int r;
    struct input_event e;

    /* inputs: the same words and events as APP.BIN's */
    CHECK(host_same(ui("touch 10 20", &r), "ok\n"));
    CHECK_EQ(r, CMD_OK);
    CHECK(ui_inject_get(&e));
    CHECK_EQ(e.type, INPUT_TOUCH);
    CHECK_EQ(e.id, TOUCH_DOWN);
    CHECK_EQ(e.x, 10);
    CHECK_EQ(e.y, 20);
    CHECK_EQ(pending(), 1);
    CHECK(host_same(ui("key EXIT", &r), "ok\n"));
    CHECK(ui_inject_get(&e));
    CHECK_EQ(e.type, INPUT_KEY);
    CHECK_EQ(e.id, KEY_EXIT);
    CHECK_EQ(pending(), 1);
    CHECK(host_same(ui("dial MAIN -2", &r), "ok\n"));
    CHECK(ui_inject_get(&e));
    CHECK_EQ(e.value, -2);
    ui("touch 999 1", &r);
    CHECK_EQ(r, CMD_USAGE);                             /* as APP.BIN: the usage line */
    ui("key NOSUCH", &r);
    CHECK_EQ(r, CMD_USAGE);
    CHECK_EQ(pending(), 0);

#ifndef KIT_UI_PLAIN
    /* the page: the app's view when it gives one, else its name */
    CHECK(host_same(ui("page", &r), "page TESTAPP\n"));
    CHECK_EQ(r, CMD_OK);
    view = "TESTAPP LOOKUP";
    CHECK(host_same(ui("page", &r), "page TESTAPP LOOKUP\n"));
    view = 0;
    CHECK(host_same(ui("page", &r), "page TESTAPP\n"));
    /* open: to the app, the words joined; an unknown one, the list */
    CHECK(host_same(ui("open LOOKUP", &r), "ok\n"));
    CHECK(host_same(asked, "LOOKUP"));
    CHECK(host_text_has("unknown page") == 0);
    opens = 0;
    ui("open NOPE", &r);
    CHECK(host_text_has("unknown page"));
    CHECK(host_text_has("MAP, LOOKUP"));
    CHECK_EQ(opens, 2);
    CHECK(host_same(asked, "LOOKUP"));                  /* nothing else asked */
    CHECK(host_same(ui("open", &r), "MAP, LOOKUP\n"));
#else
    CHECK(host_same(ui("page", &r), "page TESTAPP\n"));
    /* no views: "MENU" as APP.BIN's list starts, and nothing opened */
    ui("open", &r);
    CHECK_EQ(r, CMD_OK);
    CHECK(host_text_has("MENU (none here"));
    ui("open SET", &r);
    CHECK(host_text_has("unknown page"));
    CHECK(!host_text_has("MENU (none here"));
    CHECK_EQ(opens, 0);
#endif
    /* ShackBox's own screens: told where we are, never "unknown command" */
    CHECK(host_same(ui("main", &r), "ui: in app TESTAPP\n"));
    CHECK_EQ(r, CMD_OK);
    CHECK(host_same(ui("reload", &r), "ui: in app TESTAPP\n"));
    CHECK(host_same(ui("page extra", &r), "ui: in app TESTAPP\n"));
    CHECK(!host_text_has("unknown command"));
    ui("", &r);
    CHECK_EQ(r, CMD_USAGE);
    CHECK_EQ(pending(), 0);                             /* none of these put an input */
#ifndef KIT_UI_PLAIN
    return check_done("test_kit_ui");
#else
    return check_done("test_kit_ui_plain");
#endif
}

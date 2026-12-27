/* The password's keys (ui/secret_kbd.c with ui/popup.c, the real ones):
 * every printable ASCII character can be typed, stars but while SHOW is
 * held, no web keyboard finds it, no picture of the screen while it is
 * open, and its text gone from RAM on every way out. */
#include "host.h"
#include "host/lv_stub.h"
#include "../ui/secret_kbd.c"
#undef X
#undef Y
#undef W
#undef H
#include "../ui/popup.c"
#include "../ui/entry.h"
#include "host/secret_type.h"

static char got[2][UI_SECRET_MAX + 1];
static int got_n, follow;

static void second(const char *t)
{
    snprintf(got[1], sizeof got[1], "%s", t);
    got_n++;
}
static void done(const char *t)
{
    snprintf(got[0], sizeof got[0], "%s", t);
    got_n++;
    if (follow)
        ui_secret_kbd_open("AGAIN", "SHOW", 20, second);
}

static void type(const char *t)
{
    for (; *t; t++)
        if (!secret_type(*t)) {
            printf("no key for '%c'\n", *t);
            CHECK(!"every character has its key");
        }
}

static int clean(void)
{
    for (unsigned i = 0; i < sizeof text; i++)
        if (text[i])
            return 0;
    for (unsigned i = 0; i < sizeof shown; i++)
        if (shown[i])
            return 0;
    return len == 0;
}

static void reset(void)
{
    ui_popup_close_all();
    stub_turn();
    memset(got, 0, sizeof got);
    got_n = follow = 0;
    stub_tick += 1000;
    host_rtos_ticks += pdMS_TO_TICKS(1000);
    CHECK(!ui_secret_kbd_now() && !ui_private());
}

int main(void)
{
    char all[96];

    CHECK(!ui_private());               /* never opened */

    /* all 95, and what is typed is what is handed on */
    for (int i = 0; i < 95; i++)
        all[i] = (char)(' ' + i);
    all[95] = 0;
    ui_secret_kbd_open("PASS", "SHOW", 128, done);
    CHECK(ui_secret_kbd_now() && ui_private());
    CHECK(!ui_entry_web_open());        /* and no popup of entry.c's, nor an lv_keyboard */
    type(all);
    CHECK(stub_shows("95 / 128"));
    CHECK_STR(text, all);
    CHECK(stub_touch(tr(STR_ENTRY_ENT)));
    CHECK_STR(got[0], all);
    CHECK(clean());
    CHECK(!ui_secret_kbd_now());
    CHECK(ui_private());                /* until it is drawn over */
    host_rtos_ticks += pdMS_TO_TICKS(DRAWN_MS) - 1;
    CHECK(ui_private());
    host_rtos_ticks++;
    CHECK(!ui_private());
    reset();

    /* stars; the text only while SHOW is held */
    ui_secret_kbd_open("PASS", "SHOW", 20, done);
    type("rho De7~");
    CHECK(stub_shows("********_") && !stub_shows("rho") && !stub_shows("De7"));
    CHECK(!stub_touch("SHOW"));         /* a touch does nothing: it is held */
    CHECK(stub_hold("SHOW", LV_EVENT_PRESSED));
    CHECK(stub_shows("rho De7~_"));
    CHECK(stub_hold("SHOW", LV_EVENT_RELEASED));
    CHECK(stub_shows("********_") && !stub_shows("rho"));
    CHECK(stub_hold("SHOW", LV_EVENT_PRESSED));
    CHECK(stub_hold("SHOW", LV_EVENT_PRESS_LOST));      /* the finger slid off it */
    CHECK(stub_shows("********_") && !stub_shows("rho"));
    CHECK(stub_touch(tr(STR_ENTRY_DEL)));
    CHECK_STR(text, "rho De7");
    CHECK_EQ(text[7], 0);
    CHECK_EQ(shown[8], 0);
    type("0123456789abcdefgh");         /* no more than its most */
    CHECK_EQ(len, 20);
    CHECK_STR(text, "rho De70123456789abc");
    for (int i = 0; i < 25; i++)
        CHECK(stub_touch(tr(STR_ENTRY_DEL)));
    CHECK_EQ(len, 0);
    CHECK_STR(shown, "_");
    reset();
    CHECK(clean());

    /* a long one: its end is in the field, never wider than that */
    ui_secret_kbd_open("PASS", "SHOW", 128, done);
    for (int i = 0; i < 128; i++)
        type(i == 127 ? "Z" : "a");
    CHECK_EQ(len, 128);
    CHECK(stub_hold("SHOW", LV_EVENT_PRESSED));
    CHECK(stub_shows("aaaaaaaaZ") && !stub_shows("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));
    ui_popup_close_all();               /* closed while it is held */
    CHECK(clean());
    CHECK(!stub_hold("SHOW", LV_EVENT_RELEASED));
    CHECK(clean());
    reset();

    /* every way out without ENT */
    for (int way = 0; way < 4; way++) {
        ui_secret_kbd_open("PASS", "SHOW", 40, done);
        type("Not kept 1!");
        if (way == 0)
            ui_popup_close();
        else if (way == 1)
            ui_popup_close_all();
        else if (way == 2)
            ui_popup_close_id(ui_popup_id());
        else
            ui_secret_kbd_open("PASS", "SHOW", 40, second);     /* another over it */
        CHECK(!text[0] && len == 0);
        CHECK_EQ(got_n, 0);
        reset();
        CHECK(clean());
    }

    /* the repeat, from the first one's callback: it begins empty */
    for (int way = 0; way < 2; way++) {
        follow = 1;
        ui_secret_kbd_open("NEW", "SHOW", 40, done);
        type("First one 12345");
        CHECK(stub_touch(tr(STR_ENTRY_ENT)));
        CHECK_STR(got[0], "First one 12345");
        CHECK(ui_secret_kbd_now() && ui_private());
        CHECK_EQ(len, 0);
        for (unsigned i = 0; i < sizeof text; i++)
            CHECK_EQ(text[i], 0);
        type("Se");
        if (way) {
            CHECK(stub_touch(tr(STR_ENTRY_ENT)));
            CHECK_STR(got[1], "Se");
        } else {
            ui_popup_close();
        }
        CHECK(clean());
        reset();
    }

    /* the PIN's keys (ui/entry.c's secret ones): no picture of them either */
    CHECK(!ui_private());
    ui_entry_open_secret_digits("PIN", 20, second);
    CHECK(!ui_secret_kbd_now() && ui_private());
    ui_popup_close();
    CHECK(ui_private());
    stub_tick += DRAWN_MS;
    host_rtos_ticks += DRAWN_MS;
    CHECK(!ui_private());
    ui_entry_open("PLAIN", UI_ENTRY_CALL, "", 20, second);
    CHECK(!ui_private());
    reset();
    return check_done("test_secret_kbd");
}

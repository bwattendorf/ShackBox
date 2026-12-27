/* The entry popup's secret kind (ui/entry.c, ui/popup.c, the real ones):
 * masked and out of the web keyboard's reach whatever it is opened over or
 * from, and its text gone from RAM on every way out. */
#include "host.h"
#include "host/lv_stub.h"
#include "../ui/entry.c"
#include "../ui/popup.c"

static char got[2][UI_ENTRY_MAX + 1], got_n;
static int follow;                      /* what the callback opens: 1 a secret, 2 a plain one, 3 a PIN */

static void done(const char *t);
static void second(const char *t)
{
    snprintf(got[1], sizeof got[1], "%s", t);
    got_n++;
}
static void done(const char *t)
{
    snprintf(got[0], sizeof got[0], "%s", t);
    got_n++;
    if (follow == 1)
        ui_entry_open_secret("AGAIN", "", 20, second);
    if (follow == 2)
        ui_entry_open("PLAIN", UI_ENTRY_CALL, "", 20, second);
    if (follow == 4)
        ui_entry_open("PLAIN", UI_ENTRY_CALL, "K1AAA", 20, second);
    if (follow == 3)
        ui_entry_open_secret_digits("AGAIN", 20, second);
}

static void type(const char *t)
{
    char k[2] = { 0, 0 };

    for (; *t; t++) {
        k[0] = *t;
        CHECK(stub_touch(*t == ' ' ? tr(STR_ENTRY_SPACE) : k));
    }
}

static void ent(void)
{
    CHECK(stub_touch(tr(STR_ENTRY_ENT)));
    stub_turn();
}

/* no byte of the entry's buffer but zeros */
static int clean(void)
{
    for (unsigned i = 0; i < sizeof text; i++)
        if (text[i])
            return 0;
    return len == 0;
}

/* the open one is a secret: stars, and the web page sees no popup at all */
static void check_secret(void)
{
    CHECK(ui_entry_now());
    CHECK(!ui_entry_web_open());
    CHECK_STR(ui_entry_web_title(), "");
    CHECK_STR(ui_entry_web_text(), "");
    CHECK(!ui_entry_web_key('A'));
    CHECK(!ui_entry_web_key('1'));
    CHECK(!ui_entry_web_key('\n'));
    CHECK(!ui_entry_web_key(0x1B));
    ui_entry_web_enter_ok();
    CHECK(!ui_entry_web_enter_is_ok());
    CHECK(!ui_entry_web_key('\n'));
    CHECK(ui_entry_now());
}

static void reset(void)
{
    ui_popup_close_all();
    stub_turn();
    memset(got, 0, sizeof got);
    got_n = 0;
    follow = 0;
    CHECK(!ui_entry_now());
}

int main(void)
{
    /* a plain one: in sight, the web keyboard's too */
    ui_entry_open("CALL", UI_ENTRY_CALL, "", 20, done);
    ui_entry_web_enter_ok();
    type("K1AAA");
    CHECK(stub_shows("K1AAA_"));
    CHECK(ui_entry_web_open());
    CHECK_STR(ui_entry_web_text(), "K1AAA");
    CHECK(ui_entry_web_key('b'));
    CHECK(ui_entry_web_key('\n'));
    CHECK_STR(got[0], "K1AAAB");
    reset();

    /* a secret alone: stars, ENT hands it on, then nothing of it stays */
    ui_entry_open_secret("PASS", "", 20, done);
    type("LONG 73 SECRET");
    CHECK(stub_shows("**************_") && !stub_shows("LONG") && !stub_shows("SECRET"));
    check_secret();
    CHECK_STR(text, "LONG 73 SECRET");
    ent();
    CHECK_EQ(got_n, 1);
    CHECK_STR(got[0], "LONG 73 SECRET");
    CHECK(clean());
    CHECK(!ui_entry_now());
    reset();

    /* shut without ENT: the return key, all of them, by its id */
    for (int way = 0; way < 3; way++) {
        ui_entry_open_secret("PASS", "", 20, done);
        type("NOT KEPT 1");
        if (way == 0)
            ui_popup_close();
        else if (way == 1)
            ui_popup_close_all();
        else
            ui_popup_close_id(ui_popup_id());
        CHECK(clean());
        CHECK_EQ(got_n, 0);
        reset();
    }

    /* opened over a plain entry: masked all the same, and nothing of the
     * plain one's longer text behind it */
    ui_entry_open("CALL", UI_ENTRY_CALL, "", 20, done);
    ui_entry_web_enter_ok();
    type("ALONGCALL123");
    ui_entry_open_secret("PASS", "", 20, second);
    check_secret();
    type("ABC");
    CHECK(stub_shows("***_") && !stub_shows("ABC"));
    check_secret();
    for (unsigned i = 3; i < sizeof text; i++)
        CHECK_EQ(text[i], 0);
    ent();
    CHECK_STR(got[1], "ABC");
    CHECK(clean());
    reset();

    /* a plain one over a secret: the secret's text is gone, its own is plain */
    ui_entry_open_secret("PASS", "", 20, done);
    type("SECRET UNDER");
    ui_entry_open("CALL", UI_ENTRY_CALL, "", 20, second);
    CHECK(clean());
    type("Q0A");
    CHECK(stub_shows("Q0A_"));
    CHECK_STR(ui_entry_web_text(), "Q0A");
    reset();

    /* a secret from a secret's callback (NEW PASSPHRASE, TYPE IT AGAIN):
     * the second begins empty, is masked, shut off from the web page and
     * wiped, by ENT and without */
    for (int way = 0; way < 4; way++) {
        follow = way < 2 ? 1 : 3;
        ui_entry_open_secret("NEW", "", 20, done);
        type("FIRST ONE 12345");
        ent();
        CHECK_STR(got[0], "FIRST ONE 12345");
        CHECK(clean());                         /* the first's text, though the second is open */
        check_secret();
        type("123");
        CHECK(stub_shows("***_") && !stub_shows("123_"));
        check_secret();
        if (way & 1) {
            ui_popup_close();
            CHECK_EQ(got_n, 1);
        } else {
            ent();
            CHECK_STR(got[1], "123");
        }
        CHECK(clean());
        CHECK(!ui_entry_now());
        reset();
    }

    /* a plain one from a secret's callback: empty, and plain */
    follow = 2;
    ui_entry_open_secret("NEW", "", 20, done);
    type("FIRST ONE 12345");
    ent();
    CHECK(clean());
    CHECK(ui_entry_web_open());
    CHECK(!ui_entry_web_enter_is_ok());         /* a new popup's ENT is the operator's own */
    type("Q0A");
    CHECK(stub_shows("Q0A_"));
    ent();
    CHECK_STR(got[1], "Q0A");
    reset();

    /* ... and one with a text to begin with keeps it: only the secret goes */
    follow = 4;
    ui_entry_open_secret("NEW", "", 20, done);
    type("FIRST ONE 12345");
    ent();
    CHECK_STR(ui_entry_web_text(), "K1AAA");
    for (unsigned i = 5; i < sizeof text; i++)
        CHECK_EQ(text[i], 0);
    reset();

    /* the PIN's: digits only, masked */
    ui_entry_open_secret_digits("PIN", 20, done);
    type("654321");
    CHECK(!stub_touch("A"));
    CHECK(stub_shows("******_") && !stub_shows("654"));
    check_secret();
    ent();
    CHECK_STR(got[0], "654321");
    CHECK(clean());
    /* no picture of the screen while a secret one is on it, nor before it is
     * drawn over; a plain one hides nothing */
    ui_popup_close_all();
    host_rtos_ticks += 1000;
    follow = 0;
    CHECK(!ui_entry_private());
    ui_entry_open("PLAIN", UI_ENTRY_CALL, "", 20, done);
    CHECK(!ui_entry_private());
    ui_popup_close();
    CHECK(!ui_entry_private());
    for (int i = 0; i < 2; i++) {
        if (i)
            ui_entry_open_secret("PASS", "", 20, done);
        else
            ui_entry_open_secret_digits("PIN", 20, done);
        CHECK(ui_entry_private());
        press('1');
        if (i)
            press('\n');
        else
            ui_popup_close();
        CHECK(!ui_entry_now() && ui_entry_private());
        host_rtos_ticks += DRAWN_MS - 1;
        CHECK(ui_entry_private());
        host_rtos_ticks += 1;
        CHECK(!ui_entry_private());
    }

    return check_done("test_entry");
}

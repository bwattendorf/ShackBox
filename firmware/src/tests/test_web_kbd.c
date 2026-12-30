/* web_kbd.c: the web keyboard's keys from the page's POST bodies into a
 * stand-in focused field (Enter, Backspace, the cursor, Esc), the case of
 * no field, a password field's text as stars, the JSON the page reads, a
 * full ring, and that a transmit field's Enter never reaches it: the
 * field's transmit (here a stand-in counting calls, as psk_tx_send would
 * be) is never called from a web key, only from the operator's OK. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "web_kbd.h"

/* @s's first @t, or 0 (no string.h beside lib.h) */
static const char *find(const char *s, const char *t)
{
    for (; *s; s++) {
        int i = 0;

        while (t[i] && s[i] == t[i])
            i++;
        if (!t[i])
            return s;
    }
    return 0;
}

/* a text field as the on-screen keyboard's: the text, the cursor, its
 * Enter calling @on_enter (a transmit field's would call psk_tx_send) */
struct fake {
    char text[64];
    int cur, enters, escs, transmits, keys;
    int sends_on_enter;                 /* its Enter transmits, as the PSK line's */
};

static void fake_key(void *ctx, int k)
{
    struct fake *f = ctx;
    int n = (int)strlen(f->text);

    f->keys++;
    if (k >= 0x20 && k <= 0x7E) {
        if (n < (int)sizeof f->text - 1) {
            memmove(f->text + f->cur + 1, f->text + f->cur, (unsigned)(n - f->cur + 1));
            f->text[f->cur++] = (char)k;
        }
    } else if (k == WK_BACK) {
        if (f->cur > 0) {
            memmove(f->text + f->cur - 1, f->text + f->cur, (unsigned)(n - f->cur + 1));
            f->cur--;
        }
    } else if (k == WK_DEL) {
        if (f->cur < n)
            memmove(f->text + f->cur, f->text + f->cur + 1, (unsigned)(n - f->cur));
    } else if (k == WK_LEFT) {
        if (f->cur > 0)
            f->cur--;
    } else if (k == WK_RIGHT) {
        if (f->cur < n)
            f->cur++;
    } else if (k == WK_HOME) {
        f->cur = 0;
    } else if (k == WK_END) {
        f->cur = n;
    } else if (k == WK_ENTER) {
        f->enters++;
        if (f->sends_on_enter)
            f->transmits++;             /* what a transmit line's OK does */
    } else if (k == WK_ESC) {
        f->escs++;
    }
}

static const char *fake_text(void *ctx)
{
    return ((struct fake *)ctx)->text;
}

static struct web_kbd_field field_of(struct fake *f, const char *name, unsigned flags)
{
    return (struct web_kbd_field){ name, flags, f, fake_key, fake_text };
}

static int put_str(const char *s, uint32_t now)
{
    return web_kbd_put((const uint8_t *)s, (int)strlen(s), now);
}

static void typing(void)
{
    struct fake f = { 0 };
    struct web_kbd_field fl = field_of(&f, "MY CALL SIGN", WK_ENTER_OK);

    web_kbd_reset();
    CHECK_EQ(web_kbd_waiting(), 0);
    CHECK_EQ(put_str("va3bpf", 100), 0);
    CHECK_EQ(web_kbd_waiting(), 1);
    web_kbd_run(&fl, 110);
    CHECK_EQ(web_kbd_waiting(), 0);
    CHECK_STR(f.text, "va3bpf");                /* the field's own rules (uppercase ...) are its own */
    CHECK_EQ(put_str("\b\bXY", 120), 0);        /* Backspace twice */
    web_kbd_run(&fl, 130);
    CHECK_STR(f.text, "va3bXY");
    CHECK_EQ(put_str("\x01Z\x05!", 140), 0);    /* Home, Z, End, ! */
    web_kbd_run(&fl, 150);
    CHECK_STR(f.text, "Zva3bXY!");
    CHECK_EQ(put_str("\x02\x02\x7F", 160), 0);  /* left twice, Delete */
    web_kbd_run(&fl, 170);
    CHECK_STR(f.text, "Zva3bX!");
    CHECK_EQ(put_str("\x06Q", 180), 0);         /* right, Q */
    web_kbd_run(&fl, 190);
    CHECK_STR(f.text, "Zva3bX!Q");
    CHECK_EQ(f.enters, 0);
    /* Enter: the field's own, and no key after it in the same run (the
     * field may have closed) */
    CHECK_EQ(put_str("\rAB", 200), 0);
    web_kbd_run(&fl, 210);
    CHECK_EQ(f.enters, 1);
    CHECK_STR(f.text, "Zva3bX!Q");
    /* Esc likewise */
    CHECK_EQ(put_str("\x1b" "C", 220), 0);
    web_kbd_run(&fl, 230);
    CHECK_EQ(f.escs, 1);
    CHECK_STR(f.text, "Zva3bX!Q");
}

/* control bytes that are no key, Tab, a newline, bytes over 0x7E: dropped */
static void not_keys(void)
{
    struct fake f = { 0 };
    struct web_kbd_field fl = field_of(&f, "X", WK_ENTER_OK);
    static const uint8_t junk[] = { 0x00, 0x03, '\t', '\n', 0x80, 0xC3, 0xA9, 0xFF, 'a' };

    web_kbd_reset();
    CHECK_EQ(web_kbd_put(junk, sizeof junk, 1), 0);
    web_kbd_run(&fl, 2);
    CHECK_STR(f.text, "a");
    CHECK_EQ(f.keys, 1);
    CHECK_EQ(f.enters, 0);                      /* '\n' is not Enter */
}

static void no_field(void)
{
    struct fake f = { 0 };
    struct web_kbd_field fl = field_of(&f, "LATER", WK_ENTER_OK);
    uint32_t at = 0;
    char j[512];

    web_kbd_reset();
    CHECK_EQ(web_kbd_note(&at), WK_NOTE_NONE);
    CHECK_EQ(put_str("CQ\r", 1000), 0);
    web_kbd_run(0, 1010);                       /* nothing focused */
    CHECK_EQ(web_kbd_waiting(), 0);             /* dropped, */
    CHECK_EQ(web_kbd_note(&at), WK_NOTE_NO_FIELD);
    CHECK_EQ(at, 1010);
    web_kbd_run(&fl, 1020);                     /* never kept for the next field */
    CHECK_STR(f.text, "");
    CHECK_EQ(f.keys, 0);
    CHECK(web_kbd_json(j, sizeof j, 1030) > 0);
    CHECK(find(j, "\"note\":1") != 0);
    CHECK(web_kbd_json(j, sizeof j, 1010 + 5000) > 0);  /* the note gone after 5 s */
    CHECK(find(j, "\"note\":0") != 0);
    web_kbd_run(0, 7000);
    CHECK(web_kbd_json(j, sizeof j, 7000) > 0);
    CHECK(find(j, "\"focus\":0") != 0);
    CHECK(find(j, "\"field\":\"\"") != 0);
}

/* the field's Enter transmits (the PSK, RTTY, Olivia, Hell lines; the
 * BBS's send; anything not marked WK_ENTER_OK): a web Enter never reaches
 * it, whatever comes; the text is typed; the note asks for the radio's OK */
static void no_transmit(void)
{
    struct fake f = { 0 };
    struct web_kbd_field fl = field_of(&f, "PSK TX line", 0);
    uint32_t at;
    char j[512];

    f.sends_on_enter = 1;
    web_kbd_reset();
    CHECK_EQ(put_str("CQ CQ DE VA3BPF\r", 1), 0);
    web_kbd_run(&fl, 2);
    CHECK_STR(f.text, "CQ CQ DE VA3BPF");
    CHECK_EQ(f.enters, 0);
    CHECK_EQ(f.transmits, 0);
    CHECK_EQ(web_kbd_note(&at), WK_NOTE_PRESS_OK);
    CHECK(web_kbd_json(j, sizeof j, 3) > 0);
    CHECK(find(j, "\"enter\":0") != 0);
    CHECK(find(j, "\"note\":2") != 0);
    /* every byte there is, many times over, in every order: never Enter */
    for (int round = 0; round < 4; round++) {
        uint8_t b[WEB_KBD_PUT_MAX];

        for (int i = 0; i < 256; i += WEB_KBD_PUT_MAX) {
            for (int k = 0; k < WEB_KBD_PUT_MAX; k++)
                b[k] = (uint8_t)((round & 1 ? 255 - (i + k) : i + k) ^ (round * 37));
            CHECK_EQ(web_kbd_put(b, WEB_KBD_PUT_MAX, 10), 0);
            web_kbd_run(&fl, 11);
        }
    }
    CHECK_EQ(f.enters, 0);
    CHECK_EQ(f.transmits, 0);
    /* the operator's own OK on the radio still sends (the stand-in's
     * Enter, called by the screen, not by a web key) */
    fake_key(&f, WK_ENTER);
    CHECK_EQ(f.transmits, 1);
    /* a field marked WK_ENTER_OK takes the same Enter */
    {
        struct fake g = { 0 };
        struct web_kbd_field gl = field_of(&g, "SSID", WK_ENTER_OK);

        CHECK_EQ(put_str("\r", 20), 0);
        web_kbd_run(&gl, 21);
        CHECK_EQ(g.enters, 1);
    }
}

static void password(void)
{
    struct fake f = { 0 };
    struct web_kbd_field fl = field_of(&f, "PASSWORD", WK_PASSWORD | WK_ENTER_OK);
    char j[512];

    web_kbd_reset();
    CHECK_EQ(put_str("hunter2", 1), 0);
    web_kbd_run(&fl, 2);
    CHECK_STR(f.text, "hunter2");               /* the field has it */
    CHECK(web_kbd_json(j, sizeof j, 3) > 0);
    CHECK(find(j, "hunter") == 0);            /* the page only stars */
    CHECK(find(j, "\"text\":\"*******\"") != 0);
    CHECK(find(j, "\"pw\":1") != 0);
    CHECK(find(j, "\"field\":\"PASSWORD\"") != 0);
}

static void json(void)
{
    struct fake f = { 0 };
    struct web_kbd_field fl = field_of(&f, "A \"quoted\" \\ name", WK_ENTER_OK);
    char j[3 * WEB_KBD_TEXT_MAX + 160], small[40];

    web_kbd_reset();
    strcpy(f.text, "say \"hi\"\\");
    f.cur = (int)strlen(f.text);
    web_kbd_run(&fl, 1);
    CHECK(web_kbd_json(j, sizeof j, 2) > 0);
    CHECK_STR(j, "{\"field\":\"A \\\"quoted\\\" \\\\ name\",\"focus\":1,\"pw\":0,\"enter\":1,"
                 "\"text\":\"say \\\"hi\\\"\\\\\",\"note\":0,\"seq\":1}");
    CHECK_EQ(web_kbd_json(small, sizeof small, 3), -1);         /* does not fit: -1, never half */
    /* a line break as \n, other controls as spaces */
    strcpy(f.text, "a\nb\tc\x01");
    web_kbd_run(&fl, 4);
    CHECK(web_kbd_json(j, sizeof j, 5) > 0);
    CHECK(find(j, "\"text\":\"a\\nb c \"") != 0);
}

/* the longest JSON there can be fits WEB_KBD_JSON_MAX (web.c answers
 * from its request buffer) */
static const char *worst_text(void *ctx)
{
    return ctx;
}

static void worst(void)
{
    static char name[WEB_KBD_NAME_MAX + 1], text[WEB_KBD_TEXT_MAX + 1];
    struct web_kbd_field fl = { name, WK_ENTER_OK, text, fake_key, worst_text };
    char j[WEB_KBD_JSON_MAX];

    memset(name, '"', WEB_KBD_NAME_MAX);
    memset(text, '\\', WEB_KBD_TEXT_MAX);
    web_kbd_reset();
    web_kbd_run(&fl, 1);                        /* (the fixed part: 77 bytes with a 10-digit seq) */
    CHECK(web_kbd_json(j, sizeof j, 2) > 0);
    CHECK(WEB_KBD_JSON_MAX <= 1024);            /* web.c's REQ_MAX */
}

/* a text longer than the page is shown: its end */
static const char *long_text(void *ctx)
{
    return ctx;
}

static void long_field(void)
{
    static char t[300];
    struct web_kbd_field fl = { "BODY", WK_ENTER_OK, t, fake_key, long_text };
    char j[3 * WEB_KBD_TEXT_MAX + 160];
    const char *s;

    memset(t, 'x', sizeof t - 1);
    t[sizeof t - 2] = 'E';
    web_kbd_reset();
    web_kbd_run(&fl, 1);
    CHECK(web_kbd_json(j, sizeof j, 2) > 0);
    s = find(j, "\"text\":\"");
    CHECK(s != 0);
    if (s) {
        s += 8;
        CHECK_EQ((int)(strchr(s, '"') - s), WEB_KBD_TEXT_MAX);
        CHECK_EQ(strchr(s, '"')[-1], 'E');
    }
}

static void full(void)
{
    struct fake f = { 0 };
    struct web_kbd_field fl = field_of(&f, "X", WK_ENTER_OK);
    uint8_t b[WEB_KBD_PUT_MAX + 1];

    web_kbd_reset();
    memset(b, 'a', sizeof b);
    CHECK_EQ(web_kbd_put(b, WEB_KBD_PUT_MAX + 1, 1), -1);       /* too much for one POST */
    CHECK_EQ(web_kbd_put(b, -1, 1), -1);
    CHECK_EQ(web_kbd_put(b, WEB_KBD_PUT_MAX, 1), 0);
    CHECK_EQ(web_kbd_put(b, WEB_KBD_PUT_MAX, 1), 0);            /* the ring full */
    CHECK_EQ(web_kbd_put(b, 1, 1), -1);                         /* none taken */
    web_kbd_run(&fl, 2);
    CHECK_EQ(f.keys, 2 * WEB_KBD_PUT_MAX);
    CHECK_EQ(web_kbd_put(b, 1, 3), 0);
}

static void connected(void)
{
    char j[512];

    web_kbd_reset();
    CHECK_EQ(web_kbd_connected(0), 0);
    CHECK_EQ(web_kbd_connected(1000), 0);
    CHECK(web_kbd_json(j, sizeof j, 1000) > 0);         /* the page asking: connected */
    CHECK_EQ(web_kbd_connected(1000), 1);
    CHECK_EQ(web_kbd_connected(1000 + WEB_KBD_SEEN_MS - 1), 1);
    CHECK_EQ(web_kbd_connected(1000 + WEB_KBD_SEEN_MS), 0);
    CHECK_EQ(put_str("a", 0xFFFFFF00u), 0);             /* across the clock's wrap */
    CHECK_EQ(web_kbd_connected(0x100), 1);
}

/* "WEB KBD" on the screen: only with a page connected and a field open */
static void shown(void)
{
    char j[512];
    struct web_kbd_field f = { "CALL", 0, 0, 0, 0 };

    web_kbd_reset();
    web_kbd_run(&f, 1000);
    CHECK_EQ(web_kbd_shown(1000), 0);                   /* no page */
    CHECK(web_kbd_json(j, sizeof j, 1000) > 0);
    CHECK_EQ(web_kbd_shown(1000), 1);
    web_kbd_run(0, 1300);                               /* the field closed, the page still there */
    CHECK_EQ(web_kbd_connected(1300), 1);
    CHECK_EQ(web_kbd_shown(1300), 0);
    web_kbd_run(&f, 1600);
    CHECK_EQ(web_kbd_shown(1600), 1);
    CHECK_EQ(web_kbd_shown(1000 + WEB_KBD_SEEN_MS), 0); /* the page gone */
}

int main(void)
{
    typing();
    not_keys();
    no_field();
    no_transmit();
    password();
    json();
    long_field();
    worst();
    full();
    connected();
    shown();
    return check_done("test_web_kbd");
}

/* bt_frames.c: the Bluetooth module's frames as a made-up module sends
 * them (no real device's address or name here: 00:11:22:33:44:55 and the
 * like), and the frame log's text with every address masked. */
#include "host.h"
#include "../drivers/bt_frames.c"

static struct bt_rx rx;

/* @n bytes into the decoder: the last whole frame's length (0: none) */
static int feed(const uint8_t *b, int n)
{
    int got = 0;

    for (int i = 0; i < n; i++) {
        int k = bt_rx_byte(&rx, b[i]);

        if (k)
            got = k;
    }
    return got;
}
#define FEED(...) feed((const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }))

static const uint8_t A1[6] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55 };
static const uint8_t A2[6] = { 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F };

static void decoding(void)
{
    bt_rx_init(&rx);
    /* a frame: address, command, data; FD not kept */
    CHECK_EQ(FEED(0xFE, 0xF1, 0x15, 0xFD), 2);
    CHECK_EQ(rx.f[0], 0xF1);
    CHECK_EQ(rx.f[1], 0x15);
    /* FA..FF as FF, low nibble */
    CHECK_EQ(FEED(0xFE, 0xF1, 0x02, 0xFF, 0x0A, 0x01, 0xFF, 0x0F, 0xFD), 5);
    CHECK_EQ(rx.f[2], 0xFA);
    CHECK_EQ(rx.f[3], 0x01);
    CHECK_EQ(rx.f[4], 0xFF);
    /* bytes outside a frame: counted, skipped */
    CHECK_EQ(FEED(0x33, 0x44, 0xFE, 0xF1, 0x03, 0x00, 0xFD), 3);
    CHECK_EQ(rx.stray, 2);
    /* too short; a start inside a frame starts again */
    CHECK_EQ(FEED(0xFE, 0xF1, 0xFD), 0);
    CHECK_EQ(FEED(0xFE, 0xF1, 0x07, 0xFE, 0xF1, 0x08, 0x00, 0xFD), 3);
    CHECK_EQ(rx.f[1], 0x08);
    /* longer than the buffer: cut, never past it */
    bt_rx_init(&rx);
    CHECK_EQ(bt_rx_byte(&rx, 0xFE), 0);
    for (int i = 0; i < 200; i++)
        CHECK_EQ(bt_rx_byte(&rx, 0x41), 0);
    CHECK_EQ(bt_rx_byte(&rx, 0xFD), BT_FRAME_MAX);
}

static void addresses(void)
{
    char t[40];

    bt_addr_text(t, sizeof t, A1, 0);
    CHECK_STR(t, "00:11:22:33:44:55");
    bt_addr_text(t, sizeof t, A1, 1);
    CHECK_STR(t, "xx:xx:xx:xx:44:55");
    bt_addr_text(t, 10, A1, 0);             /* cut, ended */
    CHECK(strlen(t) < 10);
}

static void log_text(void)
{
    char t[200];
    const uint8_t *known[1] = { A2 };

    /* a device found: 02 addr cls name; the address masked */
    {
        const uint8_t d[] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x00, 0x05, 0x40, 'K', 'B' };

        bt_frame_text(t, sizeof t, 1, 0x02, d, sizeof d, 0, 0);
        CHECK_STR(t, " xx xx xx xx 44 55 00 05 40 4b 42");
    }
    /* our connect, 07 profile addr auto */
    {
        const uint8_t d[] = { 0x00, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x01 };

        bt_frame_text(t, sizeof t, 0, 0x07, d, sizeof d, 0, 0);
        CHECK_STR(t, " 00 xx xx xx xx 44 55 01");
    }
    /* its answer 07 00 00 addr .. */
    {
        const uint8_t d[] = { 0x00, 0x00, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x00 };

        bt_frame_text(t, sizeof t, 1, 0x07, d, sizeof d, 0, 0);
        CHECK_STR(t, " 00 00 xx xx xx xx 44 55 00");
    }
    /* a paired entry: i n kind addr cls .. */
    {
        const uint8_t d[] = { 0x01, 0x02, 0x04, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x24, 0x04, 0x04 };

        bt_frame_text(t, sizeof t, 1, 0x0C, d, sizeof d, 0, 0);
        CHECK_STR(t, " 01 02 04 xx xx xx xx 44 55 24 04 04");
    }
    /* a frame not known to hold one: a known address masked wherever */
    {
        const uint8_t d[] = { 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x09 };

        bt_frame_text(t, sizeof t, 1, 0x77, d, sizeof d, known, 1);
        CHECK_STR(t, " 09 xx xx xx xx 0e 0f 09");
        bt_frame_text(t, sizeof t, 1, 0x77, d, sizeof d, 0, 0);
        CHECK_STR(t, " 09 0a 0b 0c 0d 0e 0f 09");
    }
    /* too short for an address: nothing to mask */
    {
        const uint8_t d[] = { 0x00, 0x11, 0x22 };

        bt_frame_text(t, sizeof t, 1, 0x02, d, sizeof d, 0, 0);
        CHECK_STR(t, " 00 11 22");
    }
    /* a small buffer: cut, ended; no data: empty */
    bt_frame_text(t, 8, 1, 0x02, A1, 6, 0, 0);
    CHECK(strlen(t) < 8);
    bt_frame_text(t, sizeof t, 1, 0x15, 0, 0, 0, 0);
    CHECK_STR(t, "");
}

/* Open705 #68: an absent headset is paged BT_CONNECT_TRIES times after
 * the start and after a lost link, then never again, however long it
 * stays away (it was every 5 min for ever) */
static void connect_due(void)
{
    int tries = 0;
    uint32_t last = 0;                  /* the last connect's answer */

    CHECK(bt_connect_due(0, 0, 0));                     /* start-up: at once */
    CHECK(!bt_connect_due(0, 1, BT_LOST_WAIT_MS - 1));  /* lost: a wait first */
    CHECK(bt_connect_due(0, 1, BT_LOST_WAIT_MS));
    /* a day with no headset, a look every second: the start's tries only */
    for (uint32_t ms = 0; ms < 24u * 3600 * 1000; ms += 1000)
        if (bt_connect_due(tries, 0, ms - last)) {
            tries++;
            last = ms;
        }
    CHECK_EQ(tries, BT_CONNECT_TRIES);
    CHECK(!bt_connect_due(BT_CONNECT_TRIES, 0, 0xFFFFFFFFu));
    CHECK(!bt_connect_due(BT_CONNECT_TRIES, 1, 0xFFFFFFFFu));
    CHECK(BT_CONNECT_TRIES >= 1 && BT_CONNECT_TRIES <= 3);   /* at least one, no more than stock */
}

/* A made-up module's answer to a search, as bytes on the wire: two
 * devices (a keyboard whose address has an FA byte, escaped, and a
 * headset), the keyboard again with its name, one with no name, the end */
static const uint8_t SEARCH[] = {
    0xFE, 0xF1, 0x02, 0x00, 0x11, 0x22, 0x33, 0x44, 0xFF, 0x0A, 0x00, 0x05, 0x40, 0xFD,
    0xFE, 0xF1, 0x02, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x24, 0x04, 0x04,
    'T', 'e', 's', 't', ' ', 'H', 'S', 0xFD,
    0xFE, 0xF1, 0x02, 0x00, 0x11, 0x22, 0x33, 0x44, 0xFF, 0x0A, 0x00, 0x05, 0x40,
    'T', 'e', 's', 't', ' ', 'K', 'B', 0x01, 0xFD,
    0xFE, 0xF1, 0x02, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x5A, 0x02, 0x0C, 0xFD,
    0xFE, 0xF1, 0x03, 0x00, 0xFD,
};

static void search(void)
{
    struct bt_found_list l;
    struct bt_found f;
    int ended = 0;

    memset(&l, 0, sizeof l);
    bt_rx_init(&rx);
    for (unsigned i = 0; i < sizeof SEARCH; i++) {
        int n = bt_rx_byte(&rx, SEARCH[i]);

        if (n && rx.f[0] == 0xF1 && rx.f[1] == 0x02 && bt_found_parse(rx.f + 2, n - 2, 1, &f))
            bt_found_add(&l, &f);
        if (n && rx.f[1] == 0x03)
            ended = 1;
    }
    CHECK(ended);
    CHECK_EQ(l.n, 3);                           /* the keyboard once */
    CHECK_EQ(l.frames, 4);
    CHECK_EQ(l.dropped, 0);
    CHECK_EQ(l.dev[0].addr[5], 0xFA);
    CHECK_STR(l.dev[0].name, "Test KB?");       /* its name from the second; 01 not printable */
    CHECK_EQ(bt_kind_of(l.dev[0].cls), BT_KIND_KEYBOARD);
    CHECK_STR(l.dev[1].name, "Test HS");
    CHECK_EQ(bt_kind_of(l.dev[1].cls), BT_KIND_HEADSET);
    CHECK_STR(l.dev[2].name, "");
    CHECK_EQ(bt_kind_of(l.dev[2].cls), BT_KIND_PHONE);
    CHECK_EQ(l.dev[0].modes, 2);

    /* found again in the other search: its bit added, its name kept */
    {
        const uint8_t d[] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0xFA, 0x00, 0x05, 0x40 };

        CHECK(bt_found_parse(d, sizeof d, 0, &f));
        CHECK_EQ(bt_found_add(&l, &f), 0);
        CHECK_EQ(l.dev[0].modes, 3);
        CHECK_STR(l.dev[0].name, "Test KB?");
    }
    /* too short for a device: not one */
    CHECK(!bt_found_parse(SEARCH + 3, 8, 0, &f));
    /* a name longer than 16: cut */
    {
        uint8_t d[9 + 30];

        memset(d, 'N', sizeof d);
        CHECK(bt_found_parse(d, sizeof d, 0, &f));
        CHECK_EQ(strlen(f.name), BT_NAME_MAX);
    }
    /* full: every new one past BT_FOUND_MAX dropped and counted */
    memset(&l, 0, sizeof l);
    for (int i = 0; i < BT_FOUND_MAX + 3; i++) {
        uint8_t d[9] = { 0x00, 0x11, 0x22, 0x33, 0x44, (uint8_t)i, 0x24, 0x04, 0x04 };

        CHECK(bt_found_parse(d, sizeof d, 0, &f));
        CHECK_EQ(bt_found_add(&l, &f), i < BT_FOUND_MAX ? i : -1);
    }
    CHECK_EQ(l.n, BT_FOUND_MAX);
    CHECK_EQ(l.dropped, 3);
}

/* the kinds from the class of device (Assigned Numbers) */
static void kinds(void)
{
    static const struct { uint8_t c[3]; enum bt_kind k; } t[] = {
        { { 0x00, 0x05, 0x40 }, BT_KIND_KEYBOARD },     /* peripheral, keyboard */
        { { 0x00, 0x25, 0x40 }, BT_KIND_KEYBOARD },     /* + limited discoverable */
        { { 0x00, 0x05, 0xC0 }, BT_KIND_KEYBOARD },     /* keyboard and pointer */
        { { 0x00, 0x05, 0x80 }, BT_KIND_MOUSE },
        { { 0x00, 0x05, 0x08 }, BT_KIND_HID },          /* a gamepad */
        { { 0x24, 0x04, 0x04 }, BT_KIND_HEADSET },
        { { 0x20, 0x04, 0x08 }, BT_KIND_HEADSET },      /* hands-free */
        { { 0x24, 0x04, 0x14 }, BT_KIND_AUDIO },        /* a loudspeaker */
        { { 0x5A, 0x02, 0x0C }, BT_KIND_PHONE },
        { { 0x10, 0x01, 0x0C }, BT_KIND_COMPUTER },
        { { 0x00, 0x1F, 0x00 }, BT_KIND_OTHER },        /* uncategorised */
        { { 0x00, 0x00, 0x00 }, BT_KIND_OTHER },
    };

    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++)
        CHECK_EQ(bt_kind_of(t[i].c), t[i].k);
    CHECK_STR(bt_kind_name(BT_KIND_KEYBOARD), "keyboard");
    CHECK_STR(bt_kind_name((enum bt_kind)99), "other");
}

/* the commands logged in full without "bt log": every one not in the
 * list, 82 (a data device's data) among them */
static void known(void)
{
    static const uint8_t yes[] = { 0x00, 0x01, 0x02, 0x03, 0x05, 0x06, 0x07, 0x08, 0x0C, 0x0E, 0x0F,
                                   0x12, 0x15, 0x16, 0x17, 0x18, 0x1A, 0x1B, 0x1E, 0x1F, 0x20, 0x21 };
    int n = 0;

    for (unsigned i = 0; i < sizeof yes; i++)
        CHECK(bt_cmd_known(yes[i]));
    for (int c = 0; c < 256; c++)
        n += bt_cmd_known((uint8_t)c);
    CHECK_EQ(n, (int)sizeof yes);
    CHECK(!bt_cmd_known(0x82));
    CHECK(!bt_cmd_known(0x04));
    CHECK(!bt_cmd_known(0x22));
    CHECK(!bt_cmd_known(0x0D));
}

/* connect and disconnect: the frames as stock builds them; the address
 * masked in the log where stock puts it */
static void connecting(void)
{
    static const uint8_t c07[8] = { 0x01, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x03 };
    static const uint8_t c08[8] = { 0x00, 0x00, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55 };
    uint8_t d[8];
    char s[60];

    CHECK_EQ(bt_connect_data(d, 1, A1, 3), 8);
    CHECK(!memcmp(d, c07, 8));
    bt_connect_data(d, 0, A1, 1);
    CHECK_EQ(d[0], 0);
    CHECK_EQ(d[7], 1);
    CHECK_EQ(bt_disconnect_data(d, 1, A1), 8);      /* a keyboard's entry: kind 1 */
    CHECK(!memcmp(d, c08, 8));
    bt_disconnect_data(d, 2, A1);
    CHECK_EQ(d[1], 1);
    bt_disconnect_data(d, 4, A1);
    CHECK_EQ(d[1], 3);
    bt_disconnect_data(d, 0, A1);
    CHECK_EQ(d[1], 0);
    bt_frame_text(s, sizeof s, 0, 0x07, c07, 8, 0, 0);
    CHECK_STR(s, " 01 xx xx xx xx 44 55 03");
    bt_frame_text(s, sizeof s, 0, 0x08, c08, 8, 0, 0);
    CHECK_STR(s, " 00 00 xx xx xx xx 44 55");
}

/* An absent headset: each connect is answered 07 01 20 after ~5.1 s. Ours
 * sent the next one CONNECT_GAP_MS (1 s) later, for ever: one every 6 s
 * (seen on the radio, 2026-12-20). Now the wait grows with the connects
 * not answered "connected": one about every 6, 12, 30, 60, 120 s, then
 * 5 min, and starts again at a link (07 00, 16, 17, the headset's PTT). */
static void backoff(void)
{
    static const int period_s[] = { 6, 12, 30, 60, 120, 300, 300, 300 };
    int t = 0;

    CHECK_EQ(bt_connect_gap_ms(0), 0);              /* the first: at once */
    for (int i = 1; i <= 8; i++) {
        int gap = bt_connect_gap_ms(i);

        /* a connect's answer takes 5.1 s: gap + 5.1 s is the period */
        CHECK(gap >= 1000);
        CHECK_EQ((gap + 5000) / 1000, period_s[i - 1]);
        CHECK(gap >= bt_connect_gap_ms(i - 1));     /* never shorter than the one before */
    }
    CHECK_EQ(bt_connect_gap_ms(1000), 295000);      /* at most 5 min apart */
    CHECK_EQ(bt_connect_gap_ms(-3), 0);
    CHECK_EQ(bt_connect_gap_ms(0x7FFFFFFF), 295000);
    /* an hour of an absent headset: 5.1 s each, the gaps between: at most
     * 20 connects (it was 600) */
    int n = 0;

    for (t = 0; t < 3600000; n++)
        t += 5100 + bt_connect_gap_ms(n + 1);
    CHECK(n <= 20);
    CHECK(n >= 10);
}

/* "bt found"'s line: each field where it belongs, the name last (on the
 * radio it once showed the search's number as the name) */
static void found_line(void)
{
    struct bt_found f = { { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55 }, { 0x00, 0x25, 0x40 }, 2, "Test KB" };
    char s[120];

    bt_found_text(s, sizeof s, 1, &f);
    CHECK_STR(s, " 1  xx:xx:xx:xx:44:55  class 00 25 40  keyboard  search 1  \"Test KB\"");
    f.cls[1] = 0x05, f.cls[2] = 0x08, f.modes = 3;
    memcpy(f.name, "Pad", 4);
    bt_found_text(s, sizeof s, 10, &f);
    CHECK_STR(s, "10  xx:xx:xx:xx:44:55  class 00 05 08  HID       search 0+1  \"Pad\"");
    f.name[0] = 0, f.modes = 1;
    bt_found_text(s, sizeof s, 2, &f);
    CHECK_STR(s, " 2  xx:xx:xx:xx:44:55  class 00 05 08  HID       search 0  \"\"");
}

/* A pairing's question (06) and our answer to it */
static void asking(void)
{
    struct bt_ask a;
    uint8_t out[20];

    /* a passkey to type on a keyboard: addr, type 1, six ASCII digits */
    {
        const uint8_t d[] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x01, '1', '2', '3', '4', '5', '6' };

        CHECK(bt_ask_parse(d, sizeof d, &a));
        CHECK_EQ(a.type, 1);
        CHECK_EQ(a.n, 6);
        CHECK_STR(a.digits, "123456");
        CHECK_EQ(a.addr[5], 0x55);
        /* yes: "06 00" alone, no PIN after (stock adds one only for type 0) */
        CHECK_EQ(bt_answer(out, 1, &a, "0000"), 1);
        CHECK_EQ(out[0], 0);
        CHECK_EQ(bt_answer(out, 0, &a, 0), 1);
        CHECK_EQ(out[0], 1);
    }
    /* not ASCII digits: shown in hex */
    {
        const uint8_t d[] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x02, 0x01, 0xE2, 0x40 };

        CHECK(bt_ask_parse(d, sizeof d, &a));
        CHECK_STR(a.digits, "01e240");
    }
    /* a PIN asked (type 0): yes with its digits, at most 16 */
    {
        const uint8_t d[] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x00 };

        CHECK(bt_ask_parse(d, sizeof d, &a));
        CHECK_EQ(a.type, 0);
        CHECK_EQ(a.n, 0);
        CHECK_STR(a.digits, "");
        CHECK_EQ(bt_answer(out, 1, &a, "1234"), 5);
        CHECK_EQ(out[0], 0);
        CHECK_EQ(out[1], '1');
        CHECK_EQ(out[4], '4');
        CHECK_EQ(bt_answer(out, 1, &a, "12345678901234567890"), 17);
        CHECK_EQ(bt_answer(out, 1, &a, 0), 1);
        CHECK_EQ(bt_answer(out, 0, &a, "1234"), 1);     /* no: no PIN */
        CHECK_EQ(out[0], 1);
    }
    /* more than 6 after the type: 6 kept; too short: not a question */
    {
        const uint8_t d[] = { 0, 1, 2, 3, 4, 5, 1, '1', '2', '3', '4', '5', '6', '7', '8' };

        CHECK(bt_ask_parse(d, sizeof d, &a));
        CHECK_EQ(a.n, 6);
        CHECK_STR(a.digits, "123456");
        CHECK(!bt_ask_parse(d, 6, &a));
    }
}

/* a 16 / 17: the headset's, or a paired phone's */
static void links(void)
{
    static const uint8_t phone[6] = { 1, 2, 3, 4, 5, 6 }, pc[6] = { 9, 8, 7, 6, 5, 4 };
    const uint8_t *const other[] = { phone, pc };
    const uint8_t from_phone[] = { 1, 2, 3, 4, 5, 6, 2 }, from_pc[] = { 9, 8, 7, 6, 5, 4 };
    const uint8_t from_headset[] = { 1, 2, 3, 4, 5, 7, 0 };

    CHECK(!bt_link_headset(from_phone, 7, other, 2));
    CHECK(!bt_link_headset(from_pc, 6, other, 2));
    CHECK(bt_link_headset(from_headset, 7, other, 2));
    CHECK(bt_link_headset(from_phone, 7, other, 0));    /* no list yet: as before */
    CHECK(bt_link_headset(from_phone, 5, other, 2));    /* no whole address */
    CHECK(bt_link_headset(from_phone, 0, other, 2));
}

int main(void)
{
    links();
    decoding();
    addresses();
    log_text();
    search();
    kinds();
    found_line();
    known();
    connecting();
    backoff();
    connect_due();
    asking();
    return check_done("test_bt_frames");
}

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

int main(void)
{
    decoding();
    addresses();
    log_text();
    return check_done("test_bt_frames");
}

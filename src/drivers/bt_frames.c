/* The Bluetooth module's frames without the hardware: see bt_frames.h */
#include <stdint.h>
#include "bt_frames.h"
#include "lib.h"

/* ------------------------------------------------------------ receiving */

void bt_rx_init(struct bt_rx *r)
{
    r->n = -1;
    r->escaped = 0;
}

int bt_rx_byte(struct bt_rx *r, uint8_t c)
{
    if (c == 0xFE) {                        /* a frame (re)starts */
        r->n = 0;
        r->escaped = 0;
    } else if (r->n < 0) {
        r->stray++;
    } else if (c == 0xFD) {
        int n = r->n;

        r->n = -1;
        if (n >= 2)
            return n;
    } else if (c == 0xFF && !r->escaped) {
        r->escaped = 1;
    } else if (r->n < BT_FRAME_MAX) {
        r->f[r->n++] = r->escaped ? (uint8_t)(0xF0 | c) : c;
        r->escaped = 0;
    }
    return 0;
}

/* ------------------------------------------------------------ the log */

void bt_addr_text(char *out, int size, const uint8_t addr[6], int masked)
{
    int k = 0;

    for (int i = 0; i < 6 && k < size - 3; i++) {
        if (masked && i < 4)
            k += format(out + k, size - k, i ? ":xx" : "xx");
        else
            k += format(out + k, size - k, i ? ":%02x" : "%02x", addr[i]);
    }
    if (size > 0)
        out[k < size ? k : size - 1] = 0;
}

/* where a command's data has an address (the byte it starts at), from how
 * stock takes each frame and builds its own (docs/ic705/BT_FRAMES.md) */
struct at { uint8_t cmd, at; };
static const struct at from_it[] = {
    { 0x02, 0 }, { 0x05, 2 }, { 0x06, 0 }, { 0x07, 2 }, { 0x08, 1 }, { 0x0C, 3 }, { 0x0D, 3 },
    { 0x0E, 2 }, { 0x12, 0 }, { 0x13, 0 }, { 0x14, 0 }, { 0x16, 0 }, { 0x17, 0 }, { 0x18, 0 },
    { 0x19, 0 }, { 0x1A, 2 }, { 0x1B, 1 }, { 0x1E, 0 }, { 0x1F, 0 }, { 0x20, 0 }, { 0x21, 0 },
    { 0x22, 0 }, { 0x23, 0 },
};
static const struct at to_it[] = {
    { 0x05, 0 }, { 0x07, 1 }, { 0x08, 2 }, { 0x0D, 0 }, { 0x1A, 0 }, { 0x1B, 0 }, { 0x1C, 0 },
    { 0x1D, 0 },
};

static void mask_at(uint8_t *hide, int n, int at)
{
    if (at >= 0 && at + 6 <= n)
        for (int i = at; i < at + 4; i++)
            hide[i] = 1;
}

void bt_frame_text(char *out, int size, int in, uint8_t cmd, const uint8_t *data, int n,
                   const uint8_t *const *known, int nknown)
{
    uint8_t hide[BT_FRAME_MAX] = { 0 };
    const struct at *t = in ? from_it : to_it;
    int nt = in ? (int)(sizeof from_it / sizeof from_it[0]) : (int)(sizeof to_it / sizeof to_it[0]);
    int k = 0;

    if (n > BT_FRAME_MAX)
        n = BT_FRAME_MAX;
    for (int i = 0; i < nt; i++)
        if (t[i].cmd == cmd)
            mask_at(hide, n, t[i].at);
    for (int j = 0; j < nknown; j++)
        for (int at = 0; known[j] && at + 6 <= n; at++)
            if (!memcmp(data + at, known[j], 6))
                mask_at(hide, n, at);
    if (size <= 0)
        return;
    out[0] = 0;
    for (int i = 0; i < n && k < size - 4; i++)
        k += hide[i] ? format(out + k, size - k, " xx") : format(out + k, size - k, " %02x", data[i]);
}

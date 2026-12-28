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

int bt_cmd_known(uint8_t cmd)
{
    static const uint8_t bits[4] = {        /* commands 00..1F */
        0x01 | 0x02 | 0x04 | 0x08 | 0x20 | 0x40 | 0x80,     /* 00 01 02 03 05 06 07 */
        0x01 | 0x10 | 0x40 | 0x80,                          /* 08 0C 0E 0F */
        0x04 | 0x20 | 0x40 | 0x80,                          /* 12 15 16 17 */
        0x01 | 0x04 | 0x08 | 0x40 | 0x80,                   /* 18 1A 1B 1E 1F */
    };

    if (cmd == 0x20 || cmd == 0x21)
        return 1;
    return cmd < 0x20 && bits[cmd >> 3] >> (cmd & 7) & 1;
}

int bt_link_headset(const uint8_t *data, int n, const uint8_t *const *other, int nother)
{
    if (n < 6)
        return 1;
    for (int i = 0; i < nother; i++)
        if (!memcmp(data, other[i], 6))
            return 0;
    return 1;
}

/* ------------------------------------------------------------ a search */

static void name_copy(char *out, const uint8_t *in, int n)
{
    int k = 0;

    for (int i = 0; i < n && k < BT_NAME_MAX && in[i]; i++)  /* printable only: it goes on the screen */
        out[k++] = in[i] >= 0x20 && in[i] < 0x7F ? (char)in[i] : '?';
    out[k] = 0;
}

int bt_found_parse(const uint8_t *data, int n, int mode, struct bt_found *f)
{
    if (n < 9)
        return 0;
    memset(f, 0, sizeof *f);
    memcpy(f->addr, data, 6);
    memcpy(f->cls, data + 6, 3);
    f->modes = (uint8_t)(1u << (mode & 7));
    name_copy(f->name, data + 9, n - 9);
    return 1;
}

int bt_found_add(struct bt_found_list *l, const struct bt_found *f)
{
    int i;

    l->frames++;
    for (i = 0; i < l->n; i++)
        if (!memcmp(l->dev[i].addr, f->addr, 6))
            break;
    if (i == l->n) {
        if (l->n >= BT_FOUND_MAX) {
            l->dropped++;
            return -1;
        }
        l->dev[i] = *f;
        l->n++;                         /* after the entry is whole: a reader sees it so */
        return i;
    }
    l->dev[i].modes |= f->modes;
    memcpy(l->dev[i].cls, f->cls, 3);
    if (f->name[0])
        memcpy(l->dev[i].name, f->name, sizeof f->name);
    return i;
}

/* Class of device (the Bluetooth SIG's Assigned Numbers, "Class of
 * Device"): 24 bits, here most significant byte first as the module sends
 * it (24 04 04, a headset); major class bits 12..8, minor bits 7..2. */
enum bt_kind bt_kind_of(const uint8_t cls[3])
{
    uint32_t cod = (uint32_t)cls[0] << 16 | (uint32_t)cls[1] << 8 | cls[2];
    unsigned major = cod >> 8 & 0x1F, minor = cod >> 2 & 0x3F;

    switch (major) {
    case 1:
        return BT_KIND_COMPUTER;
    case 2:
        return BT_KIND_PHONE;
    case 4:                             /* audio/video: headsets, hands-free */
        return minor == 1 || minor == 2 ? BT_KIND_HEADSET : BT_KIND_AUDIO;
    case 5:                             /* peripheral: bits 5..4 keyboard, pointing */
        switch (minor >> 4) {
        case 1:
        case 3:                         /* a keyboard with a pointer */
            return BT_KIND_KEYBOARD;
        case 2:
            return BT_KIND_MOUSE;
        default:
            return BT_KIND_HID;
        }
    default:
        return BT_KIND_OTHER;
    }
}

const char *bt_kind_name(enum bt_kind k)
{
    static const char *const names[BT_KINDS] = {
        "other", "keyboard", "mouse", "HID", "headset", "audio", "phone", "computer",
    };

    return (unsigned)k < BT_KINDS ? names[k] : names[0];
}

int bt_connect_gap_ms(int tries)
{
    static const int gap[] = { 1000, 7000, 25000, 55000, 115000 };

    if (tries <= 0)
        return 0;
    return tries <= (int)(sizeof gap / sizeof gap[0]) ? gap[tries - 1] : 295000;
}

int bt_connect_due(int tries, int lost, uint32_t since_ms)
{
    uint32_t gap = tries ? (uint32_t)bt_connect_gap_ms(tries) : lost ? BT_LOST_WAIT_MS : 0;

    return tries < BT_CONNECT_TRIES && since_ms >= gap;
}

/* lib.c's format() has no "-" flag: "%-8s" would print "-8s" and leave
 * the kind for the next "%s", each after it one late (the search's number
 * where the name goes). Its "%8s" pads on the right already. */
void bt_found_text(char *out, int size, int num, const struct bt_found *f)
{
    char a[18];

    bt_addr_text(a, sizeof a, f->addr, 1);
    format(out, size, "%2d  %s  class %02x %02x %02x  %8s  search %s  \"%s\"", num, a, f->cls[0],
           f->cls[1], f->cls[2], bt_kind_name(bt_kind_of(f->cls)),
           f->modes == 3 ? "0+1" : f->modes == 2 ? "1" : "0", f->name);
}

/* ------------------------------------------------------------ a connect */

int bt_connect_data(uint8_t *out, int p, const uint8_t addr[6], int autob)
{
    out[0] = (uint8_t)p;
    memcpy(out + 1, addr, 6);
    out[7] = (uint8_t)autob;
    return 8;
}

int bt_disconnect_data(uint8_t *out, int kind, const uint8_t addr[6])
{
    out[0] = 0;
    out[1] = kind == 4 ? 3 : kind == 2 ? 1 : 0;
    memcpy(out + 2, addr, 6);
    return 8;
}

/* ------------------------------------------------------------ a pairing */

int bt_ask_parse(const uint8_t *data, int n, struct bt_ask *a)
{
    int digits = 1, k = 0;

    if (n < 7)
        return 0;
    memset(a, 0, sizeof *a);
    memcpy(a->addr, data, 6);
    a->type = data[6];
    a->n = (uint8_t)(n - 7 > 6 ? 6 : n - 7);
    memcpy(a->raw, data + 7, a->n);
    for (int i = 0; i < a->n; i++)
        digits &= a->raw[i] >= '0' && a->raw[i] <= '9';
    for (int i = 0; i < a->n; i++)
        k += format(a->digits + k, (int)sizeof a->digits - k, digits ? "%c" : "%02x", a->raw[i]);
    return 1;
}

int bt_answer(uint8_t *out, int yes, const struct bt_ask *a, const char *pin)
{
    int n = 1;

    out[0] = yes ? 0 : 1;
    if (yes && a->type == 0 && pin)     /* a PIN asked: its digits after (stock: up to 16) */
        for (int i = 0; pin[i] && n < 17; i++)
            out[n++] = (uint8_t)pin[i];
    return n;
}

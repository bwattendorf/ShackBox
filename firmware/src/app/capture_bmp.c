/* Screen capture: the pure parts. See capture_bmp.h. */
#include "capture_bmp.h"
#include "lib.h"

static void le16(uint8_t *p, unsigned v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void le32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

void cap_bmp_header(uint8_t *hdr, int w, int h)
{
    uint32_t stride = (uint32_t)cap_bmp_stride(w);
    uint32_t image = stride * (uint32_t)h;

    memset(hdr, 0, CAP_BMP_HDR);
    hdr[0] = 'B';
    hdr[1] = 'M';
    le32(hdr + 2, CAP_BMP_HDR + image);         /* file size */
    /* hdr + 6: two reserved words, 0 */
    le32(hdr + 10, CAP_BMP_HDR);                /* pixel data offset */
    le32(hdr + 14, 40);                         /* BITMAPINFOHEADER size */
    le32(hdr + 18, (uint32_t)w);                /* width */
    le32(hdr + 22, (uint32_t)-h);               /* height < 0: top-down */
    le16(hdr + 26, 1);                          /* planes */
    le16(hdr + 28, 24);                         /* bits per pixel */
    le32(hdr + 30, 0);                          /* BI_RGB, no compression */
    le32(hdr + 34, image);                      /* image size */
    le32(hdr + 38, 2835);                       /* 72 dpi, pixels per metre */
    le32(hdr + 42, 2835);
    /* hdr + 46, + 50: colours used / important, 0 */
}

void cap_row_bgr(const uint16_t *src, uint8_t *dst, int w)
{
    int stride = cap_bmp_stride(w);
    int i, o = 0;

    for (i = 0; i < w; i++) {
        unsigned px = src[i];
        unsigned r5 = (px >> 11) & 0x1f, g6 = (px >> 5) & 0x3f, b5 = px & 0x1f;

        dst[o++] = (uint8_t)((b5 << 3) | (b5 >> 2));        /* blue  first */
        dst[o++] = (uint8_t)((g6 << 2) | (g6 >> 4));        /* green */
        dst[o++] = (uint8_t)((r5 << 3) | (r5 >> 2));        /* red */
    }
    while (o < stride)                  /* the 4-byte row padding */
        dst[o++] = 0;
}

int cap_number(const char *name)
{
    static const char pre[4] = { 'S', 'C', 'R', 'N' };
    static const char ext[4] = { '.', 'B', 'M', 'P' };
    int n = 0;

    for (int i = 0; i < 4; i++)
        if ((name[i] & ~0x20) != pre[i])        /* upper-case the letter */
            return -1;
    for (int i = 4; i < 8; i++) {
        if (name[i] < '0' || name[i] > '9')
            return -1;
        n = n * 10 + name[i] - '0';
    }
    if (name[8] != '.')
        return -1;
    for (int i = 1; i < 4; i++)         /* ext[0] is the '.', already checked */
        if ((name[8 + i] & ~0x20) != ext[i])
            return -1;
    return name[12] || !n ? -1 : n;
}

void cap_name(char *out, int n)
{
    format(out, CAP_NAME_LEN + 1, "SCRN%04d.BMP", n);
}

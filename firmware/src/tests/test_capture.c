/* Screen capture's pure parts (app/capture_bmp.c): the BMP header for a
 * 480x272 24-bit top-down bitmap, the RGB565 -> B,G,R row, and the
 * SCRNnnnn.BMP name and number. No card, no radio, no LVGL (that is
 * capture.c, checked on the radio). */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../app/capture_bmp.c"

static uint32_t le32_at(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static unsigned le16_at(const uint8_t *p)
{
    return (unsigned)p[0] | (unsigned)p[1] << 8;
}

static void header(void)
{
    uint8_t h[CAP_BMP_HDR];
    int w = 480, ht = 272;

    CHECK_EQ(cap_bmp_stride(480), 1440);        /* 480*3, already a multiple of 4 */
    CHECK_EQ(cap_bmp_stride(3), 12);            /* 9 rounded up to 12 */
    CHECK_EQ(cap_bmp_file_size(480, 272), 54 + 1440 * 272);

    cap_bmp_header(h, w, ht);
    CHECK(h[0] == 'B' && h[1] == 'M');
    CHECK_EQ(le32_at(h + 2), (uint32_t)(54 + 1440 * 272));
    CHECK_EQ(le32_at(h + 6), 0u);               /* reserved */
    CHECK_EQ(le32_at(h + 10), 54u);             /* pixel data offset */
    CHECK_EQ(le32_at(h + 14), 40u);             /* info header size */
    CHECK_EQ(le32_at(h + 18), 480u);            /* width */
    CHECK_EQ((int32_t)le32_at(h + 22), -272);   /* height < 0: top-down */
    CHECK_EQ(le16_at(h + 26), 1u);              /* planes */
    CHECK_EQ(le16_at(h + 28), 24u);             /* bpp */
    CHECK_EQ(le32_at(h + 30), 0u);              /* BI_RGB */
    CHECK_EQ(le32_at(h + 34), (uint32_t)(1440 * 272));  /* image size */
}

static void row(void)
{
    uint16_t src[6] = {
        0x0000,     /* black */
        0xFFFF,     /* white */
        0xF800,     /* red (R=31) */
        0x07E0,     /* green (G=63) */
        0x001F,     /* blue (B=31) */
        0x8410,     /* mid grey: R=16 G=32 B=16 */
    };
    uint8_t dst[6 * 3 + 8];             /* room past the row to catch overruns */

    memset(dst, 0xAA, sizeof dst);
    cap_row_bgr(src, dst, 6);
    /* stored B,G,R */
    CHECK(dst[0] == 0 && dst[1] == 0 && dst[2] == 0);           /* black */
    CHECK(dst[3] == 0xFF && dst[4] == 0xFF && dst[5] == 0xFF);  /* white */
    CHECK(dst[6] == 0 && dst[7] == 0 && dst[8] == 0xFF);        /* red -> B0 G0 R255 */
    CHECK(dst[9] == 0 && dst[10] == 0xFF && dst[11] == 0);      /* green */
    CHECK(dst[12] == 0xFF && dst[13] == 0 && dst[14] == 0);     /* blue */
    /* 16/32/16: 5-bit 16 -> (16<<3)|(16>>2) = 132; 6-bit 32 -> (32<<2)|(32>>4) = 130 */
    CHECK(dst[15] == 132 && dst[16] == 130 && dst[17] == 132);
    CHECK_EQ(cap_bmp_stride(6), 20);    /* 6*3 = 18 rounded up to 20 (2 pad) */
    CHECK(dst[18] == 0 && dst[19] == 0);        /* the row padding, zeroed */
    CHECK_EQ(dst[20], 0xAA);            /* nothing written past the row */

    /* a width whose row needs padding: 3 px -> 9 bytes, stride 12, 3 zero pads */
    memset(dst, 0xAA, sizeof dst);
    cap_row_bgr(src, dst, 3);
    CHECK(dst[9] == 0 && dst[10] == 0 && dst[11] == 0);
    CHECK_EQ(dst[12], 0xAA);
}

static void names(void)
{
    char t[CAP_NAME_LEN + 1];

    cap_name(t, 1);
    CHECK(!strcmp(t, "SCRN0001.BMP"));
    cap_name(t, 42);
    CHECK(!strcmp(t, "SCRN0042.BMP"));
    cap_name(t, 9999);
    CHECK(!strcmp(t, "SCRN9999.BMP"));

    CHECK_EQ(cap_number("SCRN0001.BMP"), 1);
    CHECK_EQ(cap_number("SCRN0042.BMP"), 42);
    CHECK_EQ(cap_number("SCRN9999.BMP"), 9999);
    CHECK_EQ(cap_number("scrn0007.bmp"), 7);    /* case ignored */
    CHECK_EQ(cap_number("SCRN0000.BMP"), -1);   /* 0 is not a number */
    CHECK_EQ(cap_number("RAW00001.BIN"), -1);   /* a D-STAR capture: not ours */
    CHECK_EQ(cap_number("SCRN001.BMP"), -1);    /* too few digits */
    CHECK_EQ(cap_number("SCRN00001.BMP"), -1);  /* too many */
    CHECK_EQ(cap_number("SCRN12AB.BMP"), -1);   /* not all digits */
    CHECK_EQ(cap_number("SCRN0001.BIN"), -1);   /* wrong extension */
    CHECK_EQ(cap_number("SCRN0001.BM"), -1);    /* short extension */

    /* every name round-trips to its number */
    for (int n = 1; n <= CAP_MAX_NO; n += 137) {
        cap_name(t, n);
        CHECK_EQ(cap_number(t), n);
    }
}

int main(void)
{
    header();
    row();
    names();
    return check_done("test_capture");
}

/* Screen capture: the pure parts (capture_bmp.c), without the card, the
 * radio or LVGL, so the host tests run them (tests/test_capture.c). The
 * firmware glue (reading the frame buffer and streaming the file to the
 * card) is capture.c.
 *
 * SET > Function > Screen Capture saves the current 480x272 screen to
 * \SHACKBOX\PICTURE\SCRNnnnn.BMP, a 24-bit BGR Windows bitmap (BI_RGB,
 * top-down: a negative height, so the rows go out in screen order and the
 * file can be streamed to the card without holding it whole). nnnn is
 * 0001..9999, the next after the highest SCRNnnnn.BMP already there.
 *
 * The frame buffer is RGB565 little-endian (board.h FB); each pixel's
 * 5/6/5 bits become 8-bit B, G, R. No table, no heap, no board header. */
#ifndef CAPTURE_BMP_H
#define CAPTURE_BMP_H

#include <stdint.h>

#define CAP_BMP_HDR   54                /* BITMAPFILEHEADER (14) + BITMAPINFOHEADER (40) */
#define CAP_NAME_LEN  12                /* "SCRNnnnn.BMP" */
#define CAP_MAX_NO    9999              /* SCRN0001..SCRN9999 */

/* the bytes of one pixel row in the file: w pixels of 3 bytes, rounded up
 * to a multiple of 4 (a BMP row is 4-byte aligned) */
static inline int cap_bmp_stride(int w)
{
    return ((w * 3) + 3) & ~3;
}

/* the whole file's size for a w x h screen */
static inline int cap_bmp_file_size(int w, int h)
{
    return CAP_BMP_HDR + cap_bmp_stride(w) * h;
}

/* the 54-byte header for a w x h, 24-bit, top-down bitmap into @hdr */
void cap_bmp_header(uint8_t *hdr, int w, int h);

/* @w pixels of RGB565 (little-endian) at @src into @dst as 24-bit B,G,R;
 * @dst holds cap_bmp_stride(@w) bytes (the pad bytes past w*3 set to 0) */
void cap_row_bgr(const uint16_t *src, uint8_t *dst, int w);

/* "SCRNnnnn.BMP"'s number (1..9999), or -1 if @name is not one (8.3,
 * case ignored) */
int cap_number(const char *name);
/* "SCRN%04d.BMP" for @n (1..9999) into @out (>= CAP_NAME_LEN + 1 bytes) */
void cap_name(char *out, int n);

#endif

/* The MAP app's drawing and formatting: see map_draw.h */
#include "map_draw.h"
#include "world_st.h"                   /* WST_FT8 .. WST_DV */

uint16_t map_draw_kind_colour(uint8_t kind)
{
    switch (kind) {
    case SBX_MAP_ROAD_MINOR: return MAP_C_MINOR;
    case SBX_MAP_ROAD_MAJOR: return MAP_C_MAJOR;
    case SBX_MAP_HIGHWAY:    return MAP_C_HIWAY;
    case SBX_MAP_WATER:      return MAP_C_WATER;
    case SBX_MAP_COAST:      return MAP_C_COAST;
    default:                 return 0;
    }
}

int map_draw_kind_width(uint8_t kind)
{
    switch (kind) {
    case SBX_MAP_HIGHWAY:    return 1;  /* side 3 */
    case SBX_MAP_ROAD_MAJOR: return 0;  /* side 1 */
    case SBX_MAP_ROAD_MINOR: return 0;
    case SBX_MAP_WATER:      return 0;
    case SBX_MAP_COAST:      return 0;
    default:                 return 0;
    }
}

uint16_t map_draw_src_colour(int src)
{
    switch (src) {
    case WST_FT8:  return MAP_C_ST_FT8;
    case WST_FT4:  return MAP_C_ST_FT4;
    case WST_WSPR: return MAP_C_ST_WSPR;
    case WST_APRS: return MAP_C_ST_APRS;
    case WST_DV:   return MAP_C_ST_DV;
    default:       return MAP_C_ST_APRS;
    }
}

/* one pixel, clipped */
static void px(const struct map_fb *fb, int x, int y, uint16_t rgb)
{
    if (x >= 0 && x < fb->w && y >= 0 && y < fb->h)
        fb->px[y * fb->w + x] = rgb;
}

void map_draw_clear(const struct map_fb *fb, uint16_t rgb)
{
    int n = fb->w * fb->h;

    for (int i = 0; i < n; i++)
        fb->px[i] = rgb;
}

/* a square blob of half-width @half around (x,y) */
static void blob(const struct map_fb *fb, int x, int y, int half, uint16_t rgb)
{
    for (int dy = -half; dy <= half; dy++)
        for (int dx = -half; dx <= half; dx++)
            px(fb, x + dx, y + dy, rgb);
}

void map_draw_seg(const struct map_fb *fb, int x0, int y0, int x1, int y1, int half, uint16_t rgb)
{
    int dx = x1 - x0, dy = y1 - y0;
    int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    int sx = dx < 0 ? -1 : 1, sy = dy < 0 ? -1 : 1;
    int err, x = x0, y = y0;

    if (half < 0)
        half = 0;
    if (ax >= ay) {
        err = ax / 2;
        for (int i = 0; i <= ax; i++) {
            blob(fb, x, y, half, rgb);
            err -= ay;
            if (err < 0) {
                y += sy;
                err += ax;
            }
            x += sx;
        }
    } else {
        err = ay / 2;
        for (int i = 0; i <= ay; i++) {
            blob(fb, x, y, half, rgb);
            err -= ax;
            if (err < 0) {
                x += sx;
                err += ay;
            }
            y += sy;
        }
    }
}

void map_draw_map_seg(const struct map_fb *fb, uint8_t kind, int x0, int y0, int x1, int y1)
{
    uint16_t c = map_draw_kind_colour(kind);

    if (c || kind == SBX_MAP_ROAD_MINOR)        /* minor's colour is non-zero anyway */
        map_draw_seg(fb, x0, y0, x1, y1, map_draw_kind_width(kind), c);
}

void map_draw_dot(const struct map_fb *fb, int x, int y, int r, uint16_t rgb)
{
    if (r < 0)
        r = 0;
    blob(fb, x, y, r, rgb);
}

void map_draw_ring(const struct map_fb *fb, int x, int y, int r, uint16_t rgb)
{
    if (r < 1)
        r = 1;
    for (int d = -r; d <= r; d++) {
        px(fb, x + d, y - r, rgb);
        px(fb, x + d, y + r, rgb);
        px(fb, x - r, y + d, rgb);
        px(fb, x + r, y + d, rgb);
    }
}

void map_draw_cross(const struct map_fb *fb, int x, int y, int r, uint16_t rgb)
{
    if (r < 1)
        r = 1;
    for (int d = -r; d <= r; d++) {
        px(fb, x + d, y, rgb);
        px(fb, x, y + d, rgb);
    }
    /* a little thicker in the middle so it reads over a busy map */
    px(fb, x + 1, y, rgb);
    px(fb, x - 1, y, rgb);
}

void map_draw_scalebar(const struct map_fb *fb, int x, int y, int len, uint16_t rgb)
{
    if (len < 1)
        len = 1;
    for (int i = 0; i <= len; i++)
        px(fb, x + i, y, rgb);
    for (int d = -3; d <= 0; d++) {
        px(fb, x, y + d, rgb);
        px(fb, x + len, y + d, rgb);
    }
}

/* --------------------------------------------------------- text readouts */

/* append @s to @out at @n (within @cap, always 0-ended); the new length */
static int put(char *out, int n, int cap, const char *s)
{
    while (*s && n < cap - 1)
        out[n++] = *s++;
    if (cap > 0)
        out[n] = 0;
    return n;
}

/* an unsigned number into @out at @n (decimal); the new length */
static int put_u(char *out, int n, int cap, uint32_t v)
{
    char tmp[12];
    int k = 0;

    if (v == 0)
        tmp[k++] = '0';
    while (v) {
        tmp[k++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (k > 0 && n < cap - 1)
        out[n++] = tmp[--k];
    if (cap > 0)
        out[n] = 0;
    return n;
}

int map_fmt_distance(uint32_t metres, char *out, int cap)
{
    int n = 0;

    if (cap <= 0)
        return 0;
    out[0] = 0;
    if (metres < 1000) {
        n = put_u(out, n, cap, metres);
        n = put(out, n, cap, " m");
    } else if (metres < 100000) {
        /* one decimal of a kilometre */
        uint32_t km = metres / 1000, t = (metres % 1000) / 100;

        n = put_u(out, n, cap, km);
        n = put(out, n, cap, ".");
        n = put_u(out, n, cap, t);
        n = put(out, n, cap, " km");
    } else {
        n = put_u(out, n, cap, (metres + 500) / 1000);
        n = put(out, n, cap, " km");
    }
    return n;
}

const char *map_compass(uint16_t deg)
{
    static const char *const name[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };

    return name[((deg % 360) + 22) / 45 % 8];
}

int map_fmt_bearing(uint16_t deg, char *out, int cap)
{
    int n = 0;

    if (cap <= 0)
        return 0;
    out[0] = 0;
    deg = (uint16_t)(deg % 360);
    /* three digits, zero-padded */
    if (deg < 100)
        n = put(out, n, cap, deg < 10 ? "00" : "0");
    n = put_u(out, n, cap, deg);
    n = put(out, n, cap, " ");
    n = put(out, n, cap, map_compass(deg));
    return n;
}

int map_fmt_scale(uint32_t metres, char *out, int cap)
{
    int n = 0;

    if (cap <= 0)
        return 0;
    out[0] = 0;
    if (metres < 1000) {
        n = put_u(out, n, cap, metres);
        n = put(out, n, cap, " m");
    } else {
        n = put_u(out, n, cap, metres / 1000);
        n = put(out, n, cap, " km");
    }
    return n;
}

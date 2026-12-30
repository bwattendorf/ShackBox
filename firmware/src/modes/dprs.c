/* D-STAR position reports in the slow data: see dprs.h.
 *
 * Sources (formats only; no code taken):
 * - JARL, "Amateur radio digital communication standard" (D-STAR) STD 7.0,
 *   https://www.jarl.com/d-star/STD7_0.pdf: 6.1.3 the mini headers (0x3X
 *   simple data, 1 to 5 characters a block, D-PRS carried as simple data),
 *   6.7 the GPS mode's lines, 6.8 D-PRS ("$$CRC" and four characters, the
 *   call with its SSID, the APRS fields).
 * - Pete Loveall AE5PL, "APRS and D-STAR = D-PRS" (2007),
 *   https://www.aprs-is.net/images/D-PRS.pdf: the CRC covers the line from
 *   the call's first character to the carriage return, which is included;
 *   its example "$$CRCCE3E,AE5PL-T>API282,DSTAR*:!3302.39N/09644.66W>/" is
 *   a test here. GPS mode: NMEA sentences checked by their own XOR sum, the
 *   identification line "MYCALL I,GPS MESSAGE" with its comma ninth, a
 *   position not shown when the GPS is not in lock.
 * - TAPR, APRS Protocol Reference 1.0.1: position reports (chapter 8:
 *   "!", "=", "/" and "@" with a 7-character time; latitude DDMM.hhN,
 *   longitude DDDMM.hhW, spaces for position ambiguity), compressed
 *   positions (chapter 9: base 91, lat = 90 - y / 380926,
 *   lon = -180 + x / 190463). */
#include <string.h>

#include "crc.h"
#include "dprs.h"

void dprs_reset(dprs_rx *d)
{
    d->n = 0;
    d->bad = 0;
    d->fix = 0;
    d->ident[0] = 0;
}

void dprs_init(dprs_rx *d)
{
    memset(d, 0, sizeof(*d));
}

void dprs_gap(dprs_rx *d)
{
    d->gaps++;
    /* the line being put together lost something; with none begun, the
     * start of the next may be what was lost: either way dropped up to the
     * next carriage return or '$' */
    d->bad = 1;
}

uint16_t dprs_crc(const char *s, int n)
{
    return (uint16_t)(crc16_add(&CRC16_AX25, CRC16_AX25.start, (const uint8_t *)s, (uint32_t)n) ^
                      CRC16_AX25.xor_out);
}

static int is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static int is_upper(char c)
{
    return c >= 'A' && c <= 'Z';
}

static int hex(char c)
{
    if (is_digit(c))
        return c - '0';
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return -1;
}

/* @s, @n characters: D degree digits, two of minutes, then '.' and up to
 * any number of decimals (4 used), as NMEA and APRS write them; the
 * hemisphere apart. Degrees x 1e6, or -1. */
static int32_t angle(const char *s, int n, int deg_digits, int max_deg)
{
    int32_t deg = 0, m4 = 0;
    int i, k;

    if (n < deg_digits + 2)
        return -1;
    for (i = 0; i < deg_digits + 2; i++)
        if (!is_digit(s[i]))
            return -1;
    for (i = 0; i < deg_digits; i++)
        deg = deg * 10 + (s[i] - '0');
    m4 = ((s[deg_digits] - '0') * 10 + (s[deg_digits + 1] - '0')) * 10000;
    i = deg_digits + 2;
    if (i < n) {
        int32_t scale = 1000;

        if (s[i] != '.')
            return -1;
        for (i++, k = 0; i < n; i++, k++) {
            if (!is_digit(s[i]))
                return -1;
            if (k < 4) {
                m4 += (s[i] - '0') * scale;
                scale /= 10;
            }
        }
    }
    if (m4 >= 600000 || deg > max_deg)
        return -1;
    deg = deg * 1000000 + (m4 * 10 + 3) / 6;   /* minutes x 1e4 -> degrees x 1e6 */
    return deg > max_deg * 1000000 ? -1 : deg;
}

/* a signed angle from its field and its hemisphere letter */
static int signed_angle(const char *s, int n, char hemi, int lat, int32_t *out)
{
    int32_t a = angle(s, n, lat ? 2 : 3, lat ? 90 : 180);

    if (a < 0)
        return -1;
    if (hemi == (lat ? 'S' : 'W'))
        a = -a;
    else if (hemi != (lat ? 'N' : 'E'))
        return -1;
    *out = a;
    return 0;
}

/* ---- APRS (1.0.1 chapters 8 and 9) */

/* @v / @d in millionths, all in 32 bits */
static int32_t div_e6(uint32_t v, uint32_t d)
{
    uint32_t q = v / d, r = v % d, r4 = r * 10000u;

    return (int32_t)(q * 1000000u + (r4 / d) * 100u + ((r4 % d) * 100u + d / 2) / d);
}

static int base91(const char *s, uint32_t *v)
{
    *v = 0;
    for (int i = 0; i < 4; i++) {
        if (s[i] < 33 || s[i] > 124)
            return -1;
        *v = *v * 91u + (uint32_t)(s[i] - 33);
    }
    return 0;
}

static int table_ok(char t, int compressed)
{
    return t == '/' || t == '\\' || is_upper(t) || (compressed ? (t >= 'a' && t <= 'j') : is_digit(t));
}

int dprs_aprs_pos(const char *info, int n, int32_t *lat_e6, int32_t *lon_e6, char sym[2])
{
    const char *p;
    int m;

    if (n < 1)
        return -1;
    switch (info[0]) {
    case '!':
    case '=':
        p = info + 1;
        break;
    case '/':
    case '@':                           /* a time first: DDHHMMz, DDHHMM/, HHMMSSh */
        if (n < 8)
            return -1;
        for (int i = 1; i < 7; i++)
            if (!is_digit(info[i]) && info[i] != '_')   /* STD 7.0 6.8: '_' with no time */
                return -1;
        if (info[7] != 'z' && info[7] != '/' && info[7] != 'h')
            return -1;
        p = info + 8;
        break;
    case '$':                           /* raw NMEA as APRS data */
        sym[0] = sym[1] = 0;
        return dprs_nmea(info, n, lat_e6, lon_e6);
    default:                            /* Mic-E, objects, messages ...: no place of the sender's own here */
        return -1;
    }
    m = n - (int)(p - info);
    if (m >= 19 && (is_digit(p[0]) || p[0] == ' ')) {      /* DDMM.hhN/DDDMM.hhW> */
        char la[7], lo[8];

        if (p[4] != '.' || p[14] != '.' || !table_ok(p[8], 0))
            return -1;
        for (int i = 0; i < 7; i++)     /* ambiguity: spaces taken as 0 */
            la[i] = p[i] == ' ' && i != 4 ? '0' : p[i];
        for (int i = 0; i < 8; i++)
            lo[i] = p[9 + i] == ' ' && i != 5 ? '0' : p[9 + i];
        if (signed_angle(la, 7, p[7], 1, lat_e6) || signed_angle(lo, 8, p[17], 0, lon_e6))
            return -1;
        sym[0] = p[8];
        sym[1] = p[18];
        return 0;
    }
    if (m >= 13 && table_ok(p[0], 1)) { /* /YYYYXXXX$csT */
        uint32_t y, x;
        int32_t la, lo;

        if (base91(p + 1, &y) || base91(p + 5, &x))
            return -1;
        la = 90000000 - div_e6(y, 380926u);
        lo = div_e6(x, 190463u) - 180000000;
        if (la < -90000000 || la > 90000000 || lo < -180000000 || lo > 180000000)
            return -1;
        *lat_e6 = la;
        *lon_e6 = lo;
        sym[0] = p[0];
        sym[1] = p[9];
        return 0;
    }
    return -1;
}

/* the source's call: A-Z, 0-9 and '-' (an SSID), 1 to 9 */
static int src_call(const char *s, int n, char call[DPRS_CALL])
{
    if (n < 1 || n > 9)
        return -1;
    for (int i = 0; i < n; i++) {
        if (!is_upper(s[i]) && !is_digit(s[i]) && s[i] != '-')
            return -1;
        call[i] = s[i];
    }
    call[n] = 0;
    return 0;
}

int dprs_gpsa(const char *line, int n, char call[DPRS_CALL], int32_t *lat_e6, int32_t *lon_e6, char sym[2])
{
    int want = 0, gt = -1, colon = -1;

    if (n < 11 || memcmp(line, "$$CRC", 5) || line[9] != ',')
        return -2;
    for (int i = 5; i < 9; i++) {
        int h = hex(line[i]);

        if (h < 0)
            return -2;
        want = (want << 4) | h;
    }
    {
        uint16_t c = (uint16_t)crc16_add(&CRC16_AX25, CRC16_AX25.start, (const uint8_t *)line + 10,
                                         (uint32_t)(n - 10));
        c = (uint16_t)(crc16_add(&CRC16_AX25, c, (const uint8_t *)"\r", 1) ^ CRC16_AX25.xor_out);
        if (c != want)
            return -2;
    }
    for (int i = 10; i < n; i++) {
        if (gt < 0 && line[i] == '>')
            gt = i;
        else if (gt >= 0 && line[i] == ':') {
            colon = i;
            break;
        }
    }
    if (gt < 0 || colon < 0 || src_call(line + 10, gt - 10, call))
        return -1;
    return dprs_aprs_pos(line + colon + 1, n - colon - 1, lat_e6, lon_e6, sym);
}

/* ---- NMEA */

/* field @k (0: the sentence's name) of @s up to its '*': start, length */
static int nmea_field(const char *s, int n, int k, const char **f)
{
    int i = 1, len;

    while (k > 0 && i < n) {
        if (s[i++] == ',')
            k--;
    }
    if (k)
        return -1;
    *f = s + i;
    for (len = 0; i + len < n && s[i + len] != ',' && s[i + len] != '*'; len++)
        ;
    return len;
}

int dprs_nmea(const char *s, int n, int32_t *lat_e6, int32_t *lon_e6)
{
    int star = -1, sum = 0, la_k, st_k;
    const char *name, *f, *h;
    int len, hl;
    char st_want;

    if (n < 7 || s[0] != '$')
        return -1;
    for (int i = 1; i < n; i++) {
        if (s[i] == '*') {
            star = i;
            break;
        }
        sum ^= (uint8_t)s[i];
    }
    if (star < 0 || n != star + 3 || hex(s[star + 1]) < 0 || hex(s[star + 2]) < 0)
        return -2;
    if (((hex(s[star + 1]) << 4) | hex(s[star + 2])) != sum)
        return -2;
    n = star;
    if (nmea_field(s, n, 0, &name) != 5 || !is_upper(name[0]) || !is_upper(name[1]))
        return -1;
    if (!memcmp(name + 2, "GGA", 3)) {        /* time, lat, N, lon, E, quality */
        la_k = 2;
        st_k = 6;
        st_want = 0;                    /* anything but '0' */
    } else if (!memcmp(name + 2, "RMC", 3)) { /* time, status, lat, N, lon, E */
        la_k = 3;
        st_k = 2;
        st_want = 'A';
    } else if (!memcmp(name + 2, "GLL", 3)) { /* lat, N, lon, E, time, status */
        la_k = 1;
        st_k = 6;
        st_want = 'A';
    } else {
        return -1;
    }
    len = nmea_field(s, n, st_k, &f);
    if (len != 1 || (st_want ? f[0] != st_want : f[0] == '0'))
        return -1;                      /* no fix */
    len = nmea_field(s, n, la_k, &f);
    hl = nmea_field(s, n, la_k + 1, &h);
    if (len < 0 || hl != 1 || signed_angle(f, len, h[0], 1, lat_e6))
        return -1;
    len = nmea_field(s, n, la_k + 2, &f);
    hl = nmea_field(s, n, la_k + 3, &h);
    if (len < 0 || hl != 1 || signed_angle(f, len, h[0], 0, lon_e6))
        return -1;
    return 0;
}

/* the GPS mode's identification line, "CALLSIGN,MESSAGE": its call (to
 * the first space), or -1 */
static int ident_call(const char *s, int n, char call[DPRS_CALL])
{
    int k = 0, digits = 0, letters = 0;

    if (n < 9 || s[8] != ',')
        return -1;
    while (k < 8 && s[k] != ' ') {
        if (is_digit(s[k]))
            digits++;
        else if (is_upper(s[k]))
            letters++;
        else if (s[k] != '/')
            return -1;
        call[k] = s[k];
        k++;
    }
    call[k] = 0;
    return k >= 3 && digits && letters ? 0 : -1;
}

static void put_pos(struct dprs_pos *out, const char *call, int32_t lat, int32_t lon, int kind, const char sym[2])
{
    int i = 0;

    for (; call[i] && i < DPRS_CALL - 1; i++)
        out->call[i] = call[i];
    out->call[i] = 0;
    out->lat_e6 = lat;
    out->lon_e6 = lon;
    out->kind = (uint8_t)kind;
    out->sym[0] = sym ? sym[0] : 0;
    out->sym[1] = sym ? sym[1] : 0;
}

/* a whole line (no carriage return) */
static int line_done(dprs_rx *d, const char *my_call, struct dprs_pos *out)
{
    const char *s = d->line;
    int n = d->n, r;
    int32_t lat, lon;

    d->lines++;
    if (n >= 5 && !memcmp(s, "$$CRC", 5)) {
        char call[DPRS_CALL], sym[2];

        r = dprs_gpsa(s, n, call, &lat, &lon, sym);
        if (r == -2) {
            d->crc_bad++;
            return 0;
        }
        if (r) {
            d->no_pos++;
            return 0;
        }
        if (!my_call[0]) {              /* no header: the report's call, its SSID cut */
            for (int i = 0; call[i]; i++)
                if (call[i] == '-')
                    call[i] = 0;
        }
        put_pos(out, my_call[0] ? my_call : call, lat, lon, DPRS_GPSA, sym);
        return 1;
    }
    if (s[0] == '$') {
        r = dprs_nmea(s, n, &lat, &lon);
        if (r == -2) {
            d->sum_bad++;
            return 0;
        }
        if (r) {
            d->no_pos++;
            return 0;
        }
        if (my_call[0] || d->ident[0]) {
            put_pos(out, my_call[0] ? my_call : d->ident, lat, lon, DPRS_NMEA, 0);
            return 1;
        }
        d->fix = 1;                     /* until the identification line names it */
        d->fix_lat = lat;
        d->fix_lon = lon;
        return 0;
    }
    if (!ident_call(s, n, d->ident) && d->fix) {
        d->fix = 0;
        put_pos(out, my_call[0] ? my_call : d->ident, d->fix_lat, d->fix_lon, DPRS_NMEA, 0);
        return 1;
    }
    return 0;
}

int dprs_char(dprs_rx *d, uint8_t c, const char *my_call, struct dprs_pos *out)
{
    int r = 0;

    if (c == '\n')
        return 0;
    if (c == '\r') {
        if (!d->bad && d->n)
            r = line_done(d, my_call ? my_call : "", out);
        d->n = 0;
        d->bad = 0;
        return r;
    }
    if (c == '$' && d->bad) {           /* a line broken: a sentence's start begins again */
        d->n = 0;
        d->bad = 0;
    }
    if (c < 0x20 || c > 0x7E || d->n >= DPRS_LINE - 1)
        d->bad = 1;
    else if (!d->bad)
        d->line[d->n++] = (char)c;
    return 0;
}

int dprs_block(dprs_rx *d, const uint8_t blk[6], const char *my_call, struct dprs_pos *out)
{
    int r = 0, n = blk[0] & 0x0F;

    if ((blk[0] >> 4) != 0x3 || n < 1 || n > 5)
        return 0;                       /* not simple data */
    for (int i = 0; i < n; i++)
        r |= dprs_char(d, blk[1 + i], my_call, out);
    return r;
}

/* @v's last @n decimal digits at @p */
static char *digits(char *p, uint32_t v, int n)
{
    for (int i = n - 1; i >= 0; i--, v /= 10)
        p[i] = (char)('0' + v % 10);
    return p + n;
}

/* "DDMM.mmN": @deg degree digits, @e6 rounded to 0.01 minute */
static char *place(char *p, int32_t e6, int deg, char pos, char neg)
{
    uint32_t a = e6 < 0 ? 0u - (uint32_t)e6 : (uint32_t)e6;
    uint32_t m = (a * 3u + 250u) / 500u;        /* hundredths of a minute: 180e6 x 3 fits */

    p = digits(p, m / 6000, deg);
    p = digits(p, m % 6000 / 100, 2);
    *p++ = '.';
    p = digits(p, m % 100, 2);
    *p++ = e6 < 0 ? neg : pos;
    return p;
}

int dprs_make(char out[DPRS_TX_MAX + 1], const char *call, int32_t lat_e6, int32_t lon_e6, const char sym[2],
              const char *comment)
{
    static const char hexd[] = "0123456789ABCDEF", dest[] = ">APZ705,DSTAR*:!";
    char *p = &out[10], *end = &out[DPRS_TX_MAX - 1];   /* room for the carriage return */
    int n = 0, gap = 0;
    uint16_t crc;

    out[0] = 0;
    if (lat_e6 < -90000000 || lat_e6 > 90000000 || lon_e6 < -180000000 || lon_e6 > 180000000)
        return 0;
    for (; *call; call++) {
        char c = *call;

        if (c == ' ') {
            gap = n > 0;
            continue;
        }
        if (!is_upper(c) && !is_digit(c))
            return 0;
        if (gap)
            *p++ = '-';
        n += 1 + gap;
        gap = 0;
        *p++ = c;
        if (n > 9)
            return 0;
    }
    if (n < 3)
        return 0;
    memcpy(p, dest, sizeof dest - 1);
    p += sizeof dest - 1;
    p = place(p, lat_e6, 2, 'N', 'S');
    *p++ = sym[0];
    p = place(p, lon_e6, 3, 'E', 'W');
    *p++ = sym[1];
    for (; *comment; comment++) {
        if (p == end) {
            out[0] = 0;
            return 0;
        }
        *p++ = *comment >= 0x20 && *comment < 0x7F ? *comment : ' ';
    }
    *p++ = '\r';
    *p = 0;
    crc = dprs_crc(&out[10], (int)(p - &out[10]));
    memcpy(out, "$$CRC", 5);
    for (int i = 0; i < 4; i++)
        out[5 + i] = hexd[(crc >> (12 - 4 * i)) & 15];
    out[9] = ',';
    return (int)(p - out);
}

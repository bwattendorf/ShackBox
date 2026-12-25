/* Winlink mail's card format and the typed parts: see wl_msg.h */
#include <stdint.h>
#include "lib.h"
#include "wl_msg.h"

static const char magic[8] = { 'S', 'B', 'X', 'W', 'L', 'M', '1', 0 };
static const char box_letter[WL_BOXES] = { 'I', 'O', 'S' };

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static int printable(char c)
{
    return c >= 32 && c < 127;
}

/* @s into @n bytes at @p, NUL-padded, the last always NUL */
static void put_text(uint8_t *p, int n, const char *s)
{
    int i = 0;

    for (; s && s[i] && i < n - 1; i++)
        p[i] = (uint8_t)(printable(s[i]) ? s[i] : '?');
    for (; i < n; i++)
        p[i] = 0;
}

/* @n bytes at @p into @s (n + 1 bytes), stopped at a NUL; 0, or -1 a byte
 * that is not printable */
static int get_text(const uint8_t *p, int n, char *s)
{
    int i = 0;

    for (; i < n && p[i]; i++) {
        if (!printable((char)p[i]))
            return -1;
        s[i] = (char)p[i];
    }
    s[i] = 0;
    return 0;
}

void wl_head_pack(const struct wl_head *h, uint8_t *out)
{
    memset(out, 0, WL_HEAD);
    memcpy(out, magic, 8);
    put_text(out + 8, WL_MID_MAX + 1, h->mid);
    put32(out + 24, h->size);
    put32(out + 28, h->csize);
    put32(out + 32, h->date);
    out[36] = (uint8_t)h->flags;
    out[37] = (uint8_t)(h->flags >> 8);
    put_text(out + 38, WL_WHO_MAX + 1, h->who);
    put_text(out + 62, WL_SUBJ_MAX + 1, h->subject);
    put32(out + 124, crc32(out, 124));
}

int wl_head_unpack(const uint8_t *in, struct wl_head *h)
{
    memset(h, 0, sizeof *h);
    if (memcmp(in, magic, 8) || get32(in + 124) != crc32(in, 124))
        return -1;
    if (get_text(in + 8, WL_MID_MAX, h->mid) || !h->mid[0] || get_text(in + 38, WL_WHO_MAX, h->who) ||
        get_text(in + 62, WL_SUBJ_MAX, h->subject))
        return -1;
    h->size = get32(in + 24);
    h->csize = get32(in + 28);
    h->date = get32(in + 32);
    h->flags = (uint16_t)(in[36] | in[37] << 8);
    return 0;
}

int wl_name(int box, uint32_t n, char *out)
{
    if (box < 0 || box >= WL_BOXES || n < 1 || n > 9999999u)
        return -1;
    format(out, 13, "%c%07lu.WLM", box_letter[box], (unsigned long)n);
    return 0;
}

int wl_name_parse(const char *name, int *box, uint32_t *n)
{
    uint32_t v = 0;
    int b = -1;

    for (int i = 0; i < WL_BOXES; i++)
        if (name[0] == box_letter[i])
            b = i;
    if (b < 0)
        return -1;
    for (int i = 1; i < 8; i++) {
        if (name[i] < '0' || name[i] > '9')
            return -1;
        v = v * 10 + (uint32_t)(name[i] - '0');
    }
    if (strcmp(name + 8, ".WLM") || !v)
        return -1;
    *box = b;
    *n = v;
    return 0;
}

static char upper(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
}

/* @a (NUL-ended, @n characters): a call ("K1ABC", "K1ABC-10", "INQUIRY")
 * or name@domain; a call upper-cased in place. 0, or -1 */
static int address_ok(char *a, int n)
{
    int at = -1, letters = 0;

    if (n < 1 || n > WL_ADDR_MAX)
        return -1;
    for (int i = 0; i < n; i++) {
        if (!printable(a[i]) || a[i] == ' ' || a[i] == '"' || a[i] == '<' || a[i] == '>')
            return -1;
        if (a[i] == '@') {
            if (at >= 0)
                return -1;
            at = i;
        }
        if ((a[i] >= 'A' && a[i] <= 'Z') || (a[i] >= 'a' && a[i] <= 'z'))
            letters++;
    }
    if (at >= 0)
        return at > 0 && at < n - 1 ? 0 : -1;
    for (int i = 0; i < n; i++) {
        char c = upper(a[i]);

        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '/'))
            return -1;
        a[i] = c;
    }
    return letters ? 0 : -1;
}

int wl_to_split(const char *line, char out[][WL_ADDR_MAX + 1])
{
    int k = 0;

    for (const char *p = line;;) {
        int n = 0;

        while (*p == ' ' || *p == ',' || *p == ';' || *p == '\t')
            p++;
        if (!*p)
            break;
        if (k == WL_TO_MAX)
            return -1;
        while (*p && *p != ' ' && *p != ',' && *p != ';' && *p != '\t') {
            if (n == WL_ADDR_MAX)
                return -1;
            out[k][n++] = *p++;
        }
        out[k][n] = 0;
        if (address_ok(out[k], n))
            return -1;
        k++;
    }
    return k ? k : -1;
}

int wl_subject_ok(const char *s)
{
    int n = 0;

    for (; s[n]; n++)
        if (!printable(s[n]) || n >= WL_SUBJECT_IN)
            return -1;
    return n ? 0 : -1;
}

int wl_body_crlf(const char *in, char *out, int cap)
{
    int n = 0;

    for (int i = 0; in[i]; i++) {
        char c = in[i];

        if (c == '\r' || c == '\n') {
            if (c == '\r' && in[i + 1] == '\n')
                i++;
            if (n + 2 > cap)
                return -1;
            out[n++] = '\r';
            out[n++] = '\n';
            continue;
        }
        if (n + 1 > cap)
            return -1;
        out[n++] = printable(c) || c == '\t' ? c : '?';
    }
    if (n < cap)
        out[n] = 0;
    return n;
}

/* days since 1970-01-01 into the civil date (Hinnant's algorithm) */
static void civil(int32_t z, int *y, int *m, int *d)
{
    int32_t era, doe, yoe, doy, mp;

    z += 719468;
    era = (z >= 0 ? z : z - 146096) / 146097;
    doe = z - era * 146097;
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yoe + era * 400 + (*m <= 2));
}

int wl_unix_split(uint32_t secs, int *y, int *mo, int *d, int *hh, int *mm)
{
    if (!secs)
        return -1;
    civil((int32_t)(secs / 86400u), y, mo, d);
    *hh = (int)(secs % 86400u / 3600u);
    *mm = (int)(secs % 3600u / 60u);
    return 0;
}

uint32_t wl_unix_from(int y, int mo, int d, int hh, int mm)
{
    int32_t yy = y - (mo <= 2), era, yoe, doy, doe;

    if (y < 1970 || y > 2105 || mo < 1 || mo > 12 || d < 1 || d > 31 || hh < 0 || hh > 23 || mm < 0 || mm > 59)
        return 0;
    era = yy / 400;
    yoe = yy - era * 400;
    doy = (153 * (mo > 2 ? mo - 3 : mo + 9) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (uint32_t)(era * 146097 + doe - 719468) * 86400u + (uint32_t)(hh * 3600 + mm * 60);
}

void wl_date_text(char *out, int size, uint32_t secs)
{
    int y, mo, d, hh, mm;

    if (wl_unix_split(secs, &y, &mo, &d, &hh, &mm))
        format(out, size, "%s", "");
    else
        format(out, size, "%04d-%02d-%02d %02d:%02d UTC", y, mo, d, hh, mm);
}

void wl_row_text(char *out, int size, const struct wl_head *h)
{
    int y, mo, d, hh, mm;
    char when[16], who[11];

    if (wl_unix_split(h->date, &y, &mo, &d, &hh, &mm))
        format(when, sizeof when, "%s", "--         ");
    else
        format(when, sizeof when, "%02d-%02d %02d:%02d", mo, d, hh, mm);
    format(who, sizeof who, "%s", h->who[0] ? h->who : "?");    /* cut to 10 */
    format(out, size, "%s  %10s  %s", when, who, h->subject[0] ? h->subject : "-");   /* (lib's %10s pads on the right) */
}

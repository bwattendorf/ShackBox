/* The one-file bug report: see bug_report.h */
#include "lib.h"
#include "shackbox_bugreport.h"
#include "bug_report.h"

static int low(int c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}

static int digit(int c)
{
    return c >= '0' && c <= '9';
}

static int letter(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static int alnum(int c)
{
    return digit(c) || letter(c);
}

static int hex(int c)
{
    return digit(c) || (low(c) >= 'a' && low(c) <= 'f');
}

static const char *const private_words[] = {
    "lat", "latitude", "lon", "long", "longitude", "grid", "locator", "position", "gps", "nmea", "fix",
    "serial", "sn", "mac", "bssid", "ssid", "bt", "bdaddr", "addr", "address", "ip", "eeprom",
    "password", "passwd", "pass", "pw", "pwd", "pin", "key", "apikey", "token", "secret",
};

/* the word of @n letters at @w, any case, is one of private_words */
static int private_word(const char *w, int n)
{
    for (unsigned i = 0; i < sizeof private_words / sizeof private_words[0]; i++) {
        const char *p = private_words[i];
        int k = 0;

        while (k < n && p[k] && low(w[k]) == p[k])
            k++;
        if (k == n && !p[k])
            return 1;
    }
    return 0;
}

int bug_line_keep(const char *line)
{
    for (const char *p = line; *p; ) {
        int n = 0;

        if (!letter(*p)) {
            p++;
            continue;
        }
        while (letter(p[n]))
            n++;
        if (private_word(p, n))
            return 0;
        p += n;
    }
    return 1;
}

/* an IPv4 address at @s: its length, else 0 */
static int ipv4_at(const char *s)
{
    int i = 0;

    for (int part = 0; part < 4; part++) {
        int v = 0, d = 0;

        if (part && s[i++] != '.')
            return 0;
        while (digit(s[i]) && d < 4)
            v = v * 10 + (s[i++] - '0'), d++;
        if (!d || d > 3 || v > 255)
            return 0;
    }
    return alnum(s[i]) || (s[i] == '.' && digit(s[i + 1])) ? 0 : i;
}

/* a MAC or Bluetooth address at @s (six hex pairs, ':' or '-' between):
 * its length, else 0 */
static int mac_at(const char *s)
{
    int sep = s[2];

    if (sep != ':' && sep != '-')
        return 0;
    for (int k = 0; k < 6; k++) {
        if (!hex(s[3 * k]) || !hex(s[3 * k + 1]))
            return 0;
        if (k < 5 && s[3 * k + 2] != sep)
            return 0;
    }
    return hex(s[17]) ? 0 : 17;
}

/* a 6- or 8-character Maidenhead grid at @s: its length, else 0 */
static int grid_at(const char *s)
{
    int n;

    if (!(low(s[0]) >= 'a' && low(s[0]) <= 'r' && low(s[1]) >= 'a' && low(s[1]) <= 'r' && digit(s[2]) &&
          digit(s[3]) && low(s[4]) >= 'a' && low(s[4]) <= 'x' && low(s[5]) >= 'a' && low(s[5]) <= 'x'))
        return 0;
    n = digit(s[6]) && digit(s[7]) ? 8 : 6;
    return alnum(s[n]) ? 0 : n;
}

void bug_line_scrub(const char *in, char *out, int size)
{
    int o = 0;

    if (size <= 0)
        return;
    for (int i = 0; in[i] && o < size - 1; ) {
        int n = 0;

        if (!i || (!alnum(in[i - 1]) && in[i - 1] != '.' && in[i - 1] != ':' && in[i - 1] != '-'))
            if (!(n = ipv4_at(in + i)) && !(n = mac_at(in + i)))
                n = grid_at(in + i);
        if (n) {
            for (int k = 0; k < 3 && o < size - 1; k++)
                out[o++] = '*';
            i += n;
        } else {
            out[o++] = in[i++];
        }
    }
    out[o] = 0;
}

static void text(struct sbx_bug *b, void (*fn)(struct sbx_bug *, const uint8_t *, int), const char *s)
{
    fn(b, (const uint8_t *)s, (int)strlen(s));
}

static void section(struct sbx_bug *b, const char *name)
{
    sbx_bug_section(b, (const uint8_t *)name, (int)strlen(name));
}

static void setting(struct sbx_bug *b, const char *k, const char *v)
{
    sbx_bug_setting(b, (const uint8_t *)k, (int)strlen(k), (const uint8_t *)v, (int)strlen(v));
}

int bug_report_build(const struct bug_report_in *in, uint8_t *buf, int cap)
{
    struct sbx_bug_secrets sec;
    struct sbx_bug b;
    char line[BUG_LINE_MAX], clean[BUG_LINE_MAX];
    int left_out = 0;

    memset(&sec, 0, sizeof sec);
    for (int i = 0; i < in->n_secret && i < BUG_SECRETS && i < SBX_BUG_MAX_SECRETS; i++)
        if (in->secret[i] && in->secret[i][0]) {
            sec.values[sec.n_values] = (const uint8_t *)in->secret[i];
            sec.value_len[sec.n_values++] = (int32_t)strlen(in->secret[i]);
        }
    sbx_bug_begin(&b, buf, cap, &sec);
    section(&b, "VERSION");
    text(&b, sbx_bug_info, in->version ? in->version : "?");
    section(&b, "WHERE");
    setting(&b, "page", in->page && in->page[0] ? in->page : "(none)");
    section(&b, "SETTINGS");
    for (int i = 0; i < in->n_set && i < BUG_SETTINGS; i++)
        if (in->set_key[i] && in->set_val[i])
            setting(&b, in->set_key[i], in->set_val[i]);
    section(&b, "LOG");
    while (in->next_line && in->next_line(in->ctx, line, sizeof line) > 0) {
        if (!bug_line_keep(line)) {
            left_out++;
            continue;
        }
        bug_line_scrub(line, clean, sizeof clean);
        text(&b, sbx_bug_log, clean);
    }
    if (left_out) {
        format(line, sizeof line, "(%d log line%s left out: a private word in them)", left_out,
               left_out == 1 ? "" : "s");
        text(&b, sbx_bug_log, line);
    }
    return sbx_bug_finish(&b);
}

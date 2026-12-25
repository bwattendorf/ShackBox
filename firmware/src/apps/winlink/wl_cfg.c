/* WINLINK.TXT's text: see wl_cfg.h */
#include "lib.h"
#include "wl_cfg.h"

void wl_cfg_default(struct wl_cfg *c)
{
    memset(c, 0, sizeof *c);
    c->hours = WL_HOURS_DEFAULT;
}

int wl_key_ok(const char *k)
{
    int n = 0;

    for (; k[n]; n++)
        if (k[n] <= ' ' || k[n] > '~' || n >= WL_KEY_MAX)
            return -1;
    return n ? 0 : -1;
}

static int same_upper(const char *a, int n, const char *b)
{
    int i = 0;

    for (; i < n && b[i]; i++) {
        char c = a[i] >= 'a' && a[i] <= 'z' ? (char)(a[i] - 32) : a[i];

        if (c != b[i])
            return 0;
    }
    return i == n && !b[i];
}

/* one line, @n bytes (no line end): 1 used, 0 not */
static int line(const char *s, int n, struct wl_cfg *c)
{
    int eq = -1, k, v0, vn;
    char val[WL_KEY_MAX + 1];

    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t'))
        n--;
    while (n && (*s == ' ' || *s == '\t'))
        s++, n--;
    if (!n || *s == '#')
        return 0;
    for (k = 0; k < n; k++)
        if (s[k] == '=') {
            eq = k;
            break;
        }
    if (eq <= 0)
        return 0;
    k = eq;
    while (k && s[k - 1] == ' ')
        k--;
    v0 = eq + 1;
    while (v0 < n && s[v0] == ' ')
        v0++;
    vn = n - v0;
    if (vn > WL_KEY_MAX)
        return 0;
    memcpy(val, s + v0, (unsigned)vn);
    val[vn] = 0;
    if (same_upper(s, k, "KEY")) {
        if (vn && wl_key_ok(val))
            return 0;
        format(c->key, sizeof c->key, "%s", val);
        return 1;
    }
    if (same_upper(s, k, "AUTO_REFRESH")) {
        if (same_upper(val, vn, "ON"))
            c->auto_refresh = 1;
        else if (same_upper(val, vn, "OFF"))
            c->auto_refresh = 0;
        else
            return 0;
        return 1;
    }
    if (same_upper(s, k, "REFRESH_HOURS")) {
        int h = 0;

        if (!vn || vn > 4)
            return 0;
        for (int i = 0; i < vn; i++) {
            if (val[i] < '0' || val[i] > '9')
                return 0;
            h = h * 10 + val[i] - '0';
        }
        if (h < WL_HOURS_MIN || h > WL_HOURS_MAX)
            return 0;
        c->hours = h;
        return 1;
    }
    return 0;
}

int wl_cfg_parse(const char *text, int n, struct wl_cfg *c)
{
    int used = 0, a = 0;

    for (int i = 0; i <= n; i++)
        if (i == n || text[i] == '\n' || text[i] == '\r' || !text[i]) {
            used += line(text + a, i - a, c);
            if (i < n && !text[i])
                break;
            a = i + 1;
        }
    return used;
}

int wl_cfg_format(const struct wl_cfg *c, char *out, int cap)
{
    int n = format(out, cap,
                   "# ShackBox Winlink gateway list (docs/WINLINK.md).\r\n"
                   "# KEY: your own Winlink API access key, from a Winlink administrator.\r\n"
                   "# It is a secret: never shown or logged, sent only to api.winlink.org.\r\n"
                   "# AUTO_REFRESH ON: fetch the list when older than REFRESH_HOURS\r\n"
                   "# (Wi-Fi only, while the WL GATEWAYS page is open). REFRESH_HOURS 12..720.\r\n"
                   "KEY=%s\r\nAUTO_REFRESH=%s\r\nREFRESH_HOURS=%d\r\n",
                   c->key, c->auto_refresh ? "ON" : "OFF", c->hours);

    return n < cap ? n : -1;
}

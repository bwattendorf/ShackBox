/* The DX CLUSTER app's settings file: see dxc_cfg.h. Pure text handling,
 * no I/O; robust to junk (every bad line keeps the default). */
#include "dxc_cfg.h"
#include "lib.h"

void dxc_cfg_default(struct dxc_cfg *c)
{
    if (!c)
        return;
    c->host[0] = 0;
    c->port = DXC_PORT_DEF;
    c->band_i = c->mode_i = c->cont_i = c->need = c->spotme = 0;
}

static int digit(char ch)
{
    return ch >= '0' && ch <= '9';
}

/* the leading non-negative integer of @s[0..@n), capped at @max; @def if it
 * does not start with a digit */
static int int_of(const char *s, int n, int def, int max)
{
    long v = 0;
    int i = 0;

    if (n <= 0 || !digit(s[0]))
        return def;
    for (; i < n && digit(s[i]); i++) {
        v = v * 10 + (s[i] - '0');
        if (v > max)
            return max;
    }
    return (int)v;
}

int dxc_cfg_host_ok(const char *host)
{
    int n;

    if (!host)
        return 0;
    n = (int)strlen(host);
    if (n < 1 || n > DXC_HOST_MAX)
        return 0;
    for (int i = 0; i < n; i++) {
        char ch = host[i];

        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || digit(ch) ||
              ch == '.' || ch == '-'))
            return 0;
    }
    /* a name needs at least one letter or digit, not only dots/dashes */
    for (int i = 0; i < n; i++) {
        char ch = host[i];

        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || digit(ch))
            return 1;
    }
    return 0;
}

/* copy @src[0..@n) into @dst (@cap with the NUL), trimming trailing CR and
 * spaces; the result is always NUL-terminated */
static void copy_trim(char *dst, int cap, const char *src, int n)
{
    int w = 0;

    while (n > 0 && (src[n - 1] == ' ' || src[n - 1] == '\t' || src[n - 1] == '\r'))
        n--;
    while (n > 0 && (src[0] == ' ' || src[0] == '\t')) {
        src++;
        n--;
    }
    for (int i = 0; i < n && w < cap - 1; i++)
        dst[w++] = src[i];
    if (cap > 0)
        dst[w] = 0;
}

/* does @line[0..@n) begin with KEY= (case-insensitive)? the value's start
 * and length through @vs/@vn if so */
static int is_key(const char *line, int n, const char *key, const char **vs, int *vn)
{
    int k = (int)strlen(key), i = k;

    if (n < k + 1)
        return 0;
    for (int j = 0; j < k; j++) {
        char a = line[j], b = key[j];

        if (a >= 'a' && a <= 'z')
            a = (char)(a - 32);
        if (a != b)
            return 0;
    }
    while (i < n && (line[i] == ' ' || line[i] == '\t'))    /* spaces before '=' */
        i++;
    if (i >= n || line[i] != '=')
        return 0;
    *vs = line + i + 1;
    *vn = n - i - 1;
    return 1;
}

int dxc_cfg_parse(const char *text, int len, struct dxc_cfg *c)
{
    int i = 0;
    int have_host = 0;

    if (!c)
        return 0;
    dxc_cfg_default(c);
    if (!text || len <= 0)
        return 0;
    while (i < len) {
        const char *line = text + i, *vs;
        int n = 0, vn;

        while (i < len && text[i] != '\n') {
            i++;
            n++;
        }
        if (i < len)
            i++;                        /* step over the '\n' */
        if (n == 0 || line[0] == '#')
            continue;
        if (is_key(line, n, "HOST", &vs, &vn)) {
            char tmp[DXC_HOST_MAX + 1];

            copy_trim(tmp, (int)sizeof tmp, vs, vn);
            if (dxc_cfg_host_ok(tmp)) {
                /* lower-case for tidiness; host names are case-insensitive */
                int w = 0;

                for (; tmp[w]; w++)
                    if (tmp[w] >= 'A' && tmp[w] <= 'Z')
                        tmp[w] = (char)(tmp[w] + 32);
                for (w = 0; tmp[w] && w < DXC_HOST_MAX; w++)
                    c->host[w] = tmp[w];
                c->host[w] = 0;
                have_host = 1;
            }
        } else if (is_key(line, n, "PORT", &vs, &vn)) {
            int p = int_of(vs, vn, DXC_PORT_DEF, 65535);

            c->port = p >= 1 ? p : DXC_PORT_DEF;
        } else if (is_key(line, n, "BAND", &vs, &vn)) {
            c->band_i = int_of(vs, vn, 0, 63);
        } else if (is_key(line, n, "MODE", &vs, &vn)) {
            c->mode_i = int_of(vs, vn, 0, 63);
        } else if (is_key(line, n, "CONT", &vs, &vn)) {
            c->cont_i = int_of(vs, vn, 0, 63);
        } else if (is_key(line, n, "NEED", &vs, &vn)) {
            c->need = int_of(vs, vn, 0, 1) ? 1 : 0;
        } else if (is_key(line, n, "SPOTME", &vs, &vn)) {
            c->spotme = vn >= 1 && vs[0] == '1' && (vn == 1 || !digit(vs[1]));
        }
    }
    return have_host;
}

int dxc_cfg_format(const struct dxc_cfg *c, char *out, int cap)
{
    int n;

    if (!c || !out || cap <= 0)
        return 0;
    n = format(out, cap,
               "# ShackBox DX cluster (your call is sent as the login)\n"
               "HOST=%s\nPORT=%d\nBAND=%d\nMODE=%d\nCONT=%d\nNEED=%d\nSPOTME=%d\n",
               c->host, c->port, c->band_i, c->mode_i, c->cont_i, c->need, c->spotme);
    if (n < 0 || n >= cap)
        return 0;
    return n;
}

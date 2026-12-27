/* LOOKUP.TXT's logins: see lookup_cfg.h */
#include "lib.h"
#include "lookup_cfg.h"

/* @line[0..n) is "KEY = value" with @key: where the value starts, or -1 */
static int value_of(const char *line, int n, const char *key)
{
    int i = 0;

    while (i < n && (line[i] == ' ' || line[i] == '\t'))
        i++;
    for (; *key; key++, i++) {
        int c = i < n ? line[i] : 0;

        if ((c >= 'a' && c <= 'z' ? c - 32 : c) != *key)
            return -1;
    }
    while (i < n && (line[i] == ' ' || line[i] == '\t'))
        i++;
    return i < n && line[i] == '=' ? i + 1 : -1;
}

/* the value into @out (@max characters): 1 taken, 0 not one */
static int take(const char *v, int n, int trim, char *out, int max)
{
    if (trim) {
        while (n && (*v == ' ' || *v == '\t'))
            v++, n--;
        while (n && (v[n - 1] == ' ' || v[n - 1] == '\t'))
            n--;
    }
    if (n <= 0 || n > max)
        return 0;
    for (int i = 0; i < n; i++)
        if ((unsigned char)v[i] < 0x20 || v[i] == 0x7F)
            return 0;
    memcpy(out, v, (unsigned)n);
    out[n] = 0;
    return 1;
}

int lookup_cfg_login(const char *text, int n, int service, struct lookup_login *out)
{
    static const char *const users[] = { "QRZ_USER", "HAMQTH_USER" };
    static const char *const words[] = { "QRZ_PASSWORD", "HAMQTH_PASSWORD" };
    int user = 0, pass = 0;

    memset(out, 0, sizeof *out);
    if (service < 0 || service >= LOOKUP_LOGINS)
        return 0;
    if (n >= 3 && !memcmp(text, "\xEF\xBB\xBF", 3))     /* a PC editor's mark */
        text += 3, n -= 3;
    for (int at = 0; at < n;) {
        const char *l = text + at;
        int len = 0, v;

        while (at + len < n && l[len] != '\n')
            len++;
        at += len + 1;
        if (len && l[len - 1] == '\r')
            len--;
        if ((v = value_of(l, len, users[service])) >= 0)
            user = take(l + v, len - v, 1, out->user, LOOKUP_USER_MAX);
        else if ((v = value_of(l, len, words[service])) >= 0)
            pass = take(l + v, len - v, 0, out->pass, LOOKUP_PASS_MAX);
    }
    if (user && pass)
        return 1;
    memset(out, 0, sizeof *out);
    return 0;
}

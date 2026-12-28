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

static const char *const users[] = { "QRZ_USER", "HAMQTH_USER" };
static const char *const words[] = { "QRZ_PASSWORD", "HAMQTH_PASSWORD" };

/* the line at @at: its length without the CR, and where the next one is */
static int line_at(const char *text, int n, int at, int *next)
{
    int len = 0;

    while (at + len < n && text[at + len] != '\n')
        len++;
    *next = at + len < n ? at + len + 1 : n;
    return len && text[at + len - 1] == '\r' ? len - 1 : len;
}

int lookup_cfg_have(const char *text, int n)
{
    char v[LOOKUP_PASS_MAX + 1];
    int have = 0;

    if (n >= 3 && !memcmp(text, "\xEF\xBB\xBF", 3))
        text += 3, n -= 3;
    for (int at = 0, next; at < n; at = next) {
        int len = line_at(text, n, at, &next);

        for (int i = 0; i < 2 * LOOKUP_LOGINS; i++) {
            int p = value_of(text + at, len, i & 1 ? words[i / 2] : users[i / 2]);

            if (p < 0)
                continue;
            have &= ~(1 << i);          /* the last line of a key counts */
            if (take(text + at + p, len - p, !(i & 1), v, i & 1 ? LOOKUP_PASS_MAX : LOOKUP_USER_MAX))
                have |= 1 << i;
        }
    }
    memset(v, 0, sizeof v);
    return have;
}

int lookup_cfg_put(char *text, int n, int room, int service, int pass, const char *value)
{
    const char *key;
    char v[LOOKUP_PASS_MAX + 1];
    int len = 0, klen, vlen, head = n >= 3 && !memcmp(text, "\xEF\xBB\xBF", 3) ? 3 : 0, keep = head, bare, r = -1;

    if (service < 0 || service >= LOOKUP_LOGINS)
        return -1;
    key = pass ? words[service] : users[service];
    while (value[len])
        len++;
    if (!take(value, len, !pass, v, pass ? LOOKUP_PASS_MAX : LOOKUP_USER_MAX))
        return -1;
    klen = (int)strlen(key);
    vlen = (int)strlen(v);
    /* what stays, before anything moves */
    for (int at = head, next; at < n; at = next)
        if (value_of(text + at, line_at(text, n, at, &next), key) < 0)
            keep += next - at;
    bare = 2;                           /* a last line with no end gets one */
    if (keep + bare + klen + 1 + vlen + 2 <= room) {
        int to = head;

        for (int at = head, next; at < n; at = next)
            if (value_of(text + at, line_at(text, n, at, &next), key) < 0) {
                memmove(text + to, text + at, (unsigned)(next - at));
                to += next - at;
            }
        if (to > head && text[to - 1] != '\n')
            text[to++] = '\r', text[to++] = '\n';
        memcpy(text + to, key, (unsigned)klen);
        to += klen;
        text[to++] = '=';
        memcpy(text + to, v, (unsigned)vlen);
        to += vlen;
        text[to++] = '\r', text[to++] = '\n';
        r = to;
    }
    memset(v, 0, sizeof v);
    return r;
}

int lookup_cfg_login(const char *text, int n, int service, struct lookup_login *out)
{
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

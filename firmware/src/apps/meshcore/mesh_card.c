/* The MESHCORE app's files: see mesh_card.h */
#include "dxc_cfg.h"                    /* dxc_cfg_host_ok */
#include "lib.h"
#include "mesh_card.h"

void mesh_cfg_default(struct mesh_cfg *c)
{
    memset(c, 0, sizeof *c);
    c->port = MESH_PORT_DEF;
}

/* digits only, 0..@max: the number, -1 not one */
static long number(const char *s, int n, long max)
{
    long v = 0;

    if (n < 1 || n > 10)
        return -1;
    for (int i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9')
            return -1;
        v = v * 10 + (s[i] - '0');
        if (v > max)
            return -1;
    }
    return v;
}

int mesh_cfg_address(struct mesh_cfg *c, const char *typed)
{
    char host[MESH_HOST_MAX + 1];
    int n = (int)strlen(typed), a = 0, h;
    long port = c->port;

    while (n > a && typed[n - 1] == ' ')
        n--;
    while (a < n && typed[a] == ' ')
        a++;
    for (h = a; h < n && typed[h] != ':'; h++)
        ;
    if (h < n && (port = number(typed + h + 1, n - h - 1, 65535)) < 1)
        return 0;
    if (h - a < 1 || h - a > MESH_HOST_MAX)
        return 0;
    memcpy(host, typed + a, (unsigned)(h - a));
    host[h - a] = 0;
    if (!dxc_cfg_host_ok(host))
        return 0;
    memcpy(c->host, host, sizeof host);
    c->port = (int)port;
    return 1;
}

/* the lines of a file: the next one from *@at, its length without its end; -1 no more */
static int next_line(const char *text, int len, int *at, const char **line)
{
    int n = 0;

    if (*at >= len)
        return -1;
    *line = text + *at;
    while (*at < len && text[*at] != '\n')
        (*at)++, n++;
    (*at)++;
    if (n && (*line)[n - 1] == '\r')
        n--;
    return n;
}

static int begins(const char *line, int n, const char *key)
{
    int k = (int)strlen(key);

    return n >= k && !memcmp(line, key, (unsigned)k) ? k : 0;
}

void mesh_cfg_parse(const char *text, int len, struct mesh_cfg *c)
{
    const char *l;
    int at = 0, n, k;

    mesh_cfg_default(c);
    while ((n = next_line(text, len, &at, &l)) >= 0) {
        if ((k = begins(l, n, "HOST=")) != 0 && n - k <= MESH_HOST_MAX) {
            char t[MESH_HOST_MAX + 1];
            int colon = 0;

            memcpy(t, l + k, (unsigned)(n - k));
            t[n - k] = 0;
            for (int i = 0; t[i]; i++)
                colon |= t[i] == ':';
            if (!colon)
                mesh_cfg_address(c, t);
        } else if ((k = begins(l, n, "PORT=")) != 0) {
            long p = number(l + k, n - k, 65535);

            if (p >= 1)
                c->port = (int)p;
        } else if ((k = begins(l, n, "AUTO=")) != 0) {
            c->on_open = n - k == 1 && l[k] == '1';
        }
    }
}

int mesh_cfg_format(const struct mesh_cfg *c, char *out, int cap)
{
    int n = format(out, cap, "# MESHCORE: your LoRa board on your own network\nHOST=%s\nPORT=%d\nAUTO=%d\n", c->host,
                   c->port, c->on_open);

    return n > 0 && n < cap - 1 ? n : 0;
}

int mesh_msgs_format(void *work, char *out, int cap)
{
    static struct sbx_mesh_message m;
    struct sbx_mesh_status s;
    int n;

    if (cap < MESH_LINE_MAX || sbx_mesh_status(work, &s))
        return 0;
    n = format(out, cap, "# MESHCORE's last messages, the oldest first: in or out, c channel or n node, dB x 4, time, text\n");
    for (int i = s.messages - 1; i >= 0; i--) {
        if (sbx_mesh_message(work, i, &m) || cap - n < MESH_LINE_MAX + 1)
            break;
        n += format(out + n, cap - n, "%s,", m.mine ? "out" : "in");
        if (m.channel != SBX_MESH_DIRECT) {
            n += format(out + n, cap - n, "c%u,", (unsigned)m.channel);
        } else {
            out[n++] = 'n';
            for (int k = 0; k < 6; k++)
                n += format(out + n, cap - n, "%02x", m.key[k]);
            out[n++] = ',';
        }
        if (m.has_snr)
            n += format(out + n, cap - n, "%d,", (int)m.snr4);
        else
            n += format(out + n, cap - n, "-,");
        n += format(out + n, cap - n, "%lu,%s\n", (unsigned long)m.time, m.text);
    }
    return n;
}

/* the field at *@at up to its comma: its length, *@at past it; -1 no comma */
static int field(const char *l, int n, int *at, const char **f)
{
    int k = 0;

    *f = l + *at;
    while (*at < n && l[*at] != ',')
        (*at)++, k++;
    if (*at >= n)
        return -1;
    (*at)++;
    return k;
}

static int hex(char c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static int message_of(const char *l, int n, struct sbx_mesh_message *m)
{
    const char *f;
    int at = 0, k;
    long v;

    memset(m, 0, sizeof *m);
    k = field(l, n, &at, &f);
    if (k == 3 && !memcmp(f, "out", 3))
        m->mine = 1;
    else if (k != 2 || memcmp(f, "in", 2))
        return 0;
    k = field(l, n, &at, &f);
    if (k > 1 && f[0] == 'c') {
        if ((v = number(f + 1, k - 1, SBX_MESH_DIRECT - 1)) < 0)
            return 0;
        m->channel = (uint8_t)v;
    } else if (k == 13 && f[0] == 'n') {
        m->channel = SBX_MESH_DIRECT;
        for (int i = 0; i < 6; i++) {
            int a = hex(f[1 + 2 * i]), b = hex(f[2 + 2 * i]);

            if (a < 0 || b < 0)
                return 0;
            m->key[i] = (uint8_t)(a << 4 | b);
        }
    } else {
        return 0;
    }
    k = field(l, n, &at, &f);
    if (k < 1)
        return 0;
    if (k != 1 || f[0] != '-') {
        int neg = f[0] == '-';

        if ((v = number(f + neg, k - neg, 128 - !neg)) < 0)
            return 0;
        m->has_snr = 1;
        m->snr4 = (int8_t)(neg ? -v : v);
    }
    k = field(l, n, &at, &f);
    if (k < 1 || k > 10)
        return 0;
    for (int i = 0; i < k; i++) {
        if (f[i] < '0' || f[i] > '9' || m->time > (0xFFFFFFFFu - (uint32_t)(f[i] - '0')) / 10)
            return 0;
        m->time = m->time * 10 + (uint32_t)(f[i] - '0');
    }
    k = n - at;
    if (k < 1 || k > 164)
        return 0;
    memcpy(m->text, l + at, (unsigned)k);
    return 1;
}

int mesh_msgs_parse(void *work, const char *text, int len)
{
    static struct sbx_mesh_message m;
    const char *l;
    int at = 0, n, got = 0;

    while ((n = next_line(text, len, &at, &l)) >= 0)
        if (n && l[0] != '#' && message_of(l, n, &m) && !sbx_mesh_restore(work, &m))
            got++;
    return got;
}

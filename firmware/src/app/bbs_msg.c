/* The BBS's messages: see bbs_msg.h */
#include "bbs_msg.h"
#include "lib.h"

/* ------------------------------------------------------------ names */

int bbs_msg_name(uint16_t number, char *out)
{
    if (!number) {
        out[0] = 0;
        return -1;
    }
    memcpy(out, "MSG", 3);
    for (int i = 7, v = number; i >= 3; i--, v /= 10)
        out[i] = (char)('0' + v % 10);
    memcpy(out + 8, ".TXT", 5);
    return 0;
}

static int up(int c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

int bbs_msg_number(const char *name)
{
    static const char ext[] = ".TXT";
    long v = 0;

    if (!name || up(name[0]) != 'M' || up(name[1]) != 'S' || up(name[2]) != 'G')
        return -1;
    for (int i = 3; i < 8; i++) {
        if (name[i] < '0' || name[i] > '9')
            return -1;
        v = v * 10 + (name[i] - '0');
    }
    for (int i = 0; i < 4; i++)
        if (up(name[8 + i]) != ext[i])
            return -1;
    if (name[12] || v < 1 || v > 65535)
        return -1;
    return (int)v;
}

/* ------------------------------------------------------------ the text */

int bbs_clean(char *dst, int size, const char *src, int max, int keep_cr)
{
    int n = 0;

    if (size <= 0)
        return 0;
    for (int i = 0; (max < 0 || i < max) && src[i] && n < size - 1; i++) {
        unsigned char c = (unsigned char)src[i];

        if (c == '\t')
            c = ' ';
        if ((c >= 0x20 && c < 0x7F) || (keep_cr && c == '\r'))
            dst[n++] = (char)c;
    }
    dst[n] = 0;
    return n;
}

/* text into out at *k: 0, or -1 when it does not fit */
static int put(char *out, int size, int *k, const char *s, int n)
{
    if (n < 0 || *k + n >= size)
        return -1;
    memcpy(out + *k, s, (unsigned)n);
    *k += n;
    return 0;
}

static int put_s(char *out, int size, int *k, const char *s)
{
    return put(out, size, k, s, (int)strlen(s));
}

/* "Key: value\r\n", the value cleaned */
static int put_field(char *out, int size, int *k, const char *key, const char *v, int max)
{
    char c[64];
    int n = bbs_clean(c, sizeof c, v, max, 0);

    if (put_s(out, size, k, key) || put(out, size, k, ": ", 2) || put(out, size, k, c, n) ||
        put(out, size, k, "\r\n", 2))
        return -1;
    return 0;
}

int bbs_msg_format(char *out, int size, const sbx_bbs_msg *m)
{
    char num[8];
    int k = 0, r;

    if (!out || size <= 0)
        return -1;
    out[0] = 0;
    format(num, sizeof num, "%u", (unsigned)m->number);
    r = put_s(out, size, &k, "# Open705 BBS message (MENU > PACKET > BBS)\r\n");
    r |= put_field(out, size, &k, "Number", num, -1);
    r |= put_field(out, size, &k, "From", m->from, (int)sizeof m->from);
    r |= put_field(out, size, &k, "To", m->to, (int)sizeof m->to);
    r |= put_field(out, size, &k, "Subject", m->subject, (int)sizeof m->subject);
    r |= put_field(out, size, &k, "Read", m->read ? "1" : "0", -1);
    r |= put(out, size, &k, "\r\n", 2);
    for (int i = 0; !r && i < (int)sizeof m->body && m->body[i]; i++) {
        unsigned char c = (unsigned char)m->body[i];

        if (c == '\r')
            r = put(out, size, &k, "\r\n", 2);
        else if (c == '\t')
            r = put(out, size, &k, " ", 1);
        else if (c >= 0x20 && c < 0x7F)
            r = put(out, size, &k, (const char *)&m->body[i], 1);
    }
    if (r) {
        out[0] = 0;
        return -1;
    }
    out[k] = 0;
    return k;
}

static int same_key(const char *a, int n, const char *key)
{
    int i;

    for (i = 0; i < n && key[i]; i++)
        if (up(a[i]) != up(key[i]))
            return 0;
    return i == n && !key[i];
}

int bbs_msg_parse(const char *in, int n, sbx_bbs_msg *m)
{
    int i = 0, body = -1, has_from = 0, has_to = 0, b = 0;

    memset(m, 0, sizeof *m);
    if (!in || n <= 0)
        return -1;
    while (i < n) {                     /* the header, a line at a time */
        int s = i, e, colon = -1, v;

        while (i < n && in[i] != '\r' && in[i] != '\n')
            i++;
        e = i;
        if (i < n && in[i] == '\r')
            i++;
        if (i < n && in[i] == '\n')    /* LF alone, or CR LF's */
            i++;
        if (e == s) {                   /* the empty line */
            body = i;
            break;
        }
        if (in[s] == '#')
            continue;
        for (int j = s; j < e; j++)
            if (in[j] == ':') {
                colon = j;
                break;
            }
        if (colon < 0)
            continue;                   /* not "Key: value": skipped */
        {
            int ke = colon;

            while (ke > s && in[ke - 1] == ' ')
                ke--;
            v = colon + 1;
            while (v < e && (in[v] == ' ' || in[v] == '\t'))
                v++;
            while (e > v && (in[e - 1] == ' ' || in[e - 1] == '\t'))
                e--;
            if (same_key(in + s, ke - s, "From"))
                has_from = bbs_clean(m->from, sizeof m->from, in + v, e - v, 0) > 0;
            else if (same_key(in + s, ke - s, "To"))
                has_to = bbs_clean(m->to, sizeof m->to, in + v, e - v, 0) > 0;
            else if (same_key(in + s, ke - s, "Subject"))
                bbs_clean(m->subject, sizeof m->subject, in + v, e - v, 0);
            else if (same_key(in + s, ke - s, "Read"))
                m->read = e > v && in[v] == '1';
        }
    }
    if (body < 0 || !has_from || !has_to) {
        memset(m, 0, sizeof *m);
        return -1;
    }
    for (i = body; i < n && b < (int)sizeof m->body - 1; i++) {
        unsigned char c = (unsigned char)in[i];

        if (c == '\r' || c == '\n') {
            if (c == '\r' && i + 1 < n && in[i + 1] == '\n')
                i++;                    /* CR LF: one line's end */
            m->body[b++] = '\r';
        } else if (c == '\t') {
            m->body[b++] = ' ';
        } else if (c >= 0x20 && c < 0x7F) {
            m->body[b++] = (char)c;
        }
    }
    m->body[b] = 0;
    return 0;
}

/* ------------------------------------------------------------ the mailbox */

void bbs_box_init(struct bbs_box *b)
{
    memset(b, 0, sizeof *b);
    b->next = 1;
}

static void box_cut(struct bbs_box *b, int i)       /* message i out of the list */
{
    memmove(&b->msg[i], &b->msg[i + 1], (unsigned)(b->n - i - 1) * sizeof b->msg[0]);
    memmove(&b->dirty[i], &b->dirty[i + 1], (unsigned)(b->n - i - 1));
    b->n--;
}

static void box_insert(struct bbs_box *b, int i, const sbx_bbs_msg *m, int dirty)
{
    memmove(&b->msg[i + 1], &b->msg[i], (unsigned)(b->n - i) * sizeof b->msg[0]);
    memmove(&b->dirty[i + 1], &b->dirty[i], (unsigned)(b->n - i));
    b->msg[i] = *m;
    b->dirty[i] = (uint8_t)dirty;
    b->n++;
}

int bbs_box_find(const struct bbs_box *b, uint16_t number)
{
    for (int i = 0; i < b->n; i++)
        if (b->msg[i].number == number)
            return i;
    return -1;
}

int bbs_box_put(struct bbs_box *b, const sbx_bbs_msg *m)
{
    int i = 0;

    if (!m->number || bbs_box_find(b, m->number) >= 0)
        return -1;
    if (m->number >= b->next)
        b->next = m->number == 65535 ? 0 : (uint16_t)(m->number + 1);
    if (b->n == BBS_MSGS) {
        b->dropped++;
        if (m->number < b->msg[0].number)
            return 0;                   /* older than all kept: not kept */
        box_cut(b, 0);                  /* the oldest goes (its file stays) */
    }
    while (i < b->n && b->msg[i].number < m->number)
        i++;
    box_insert(b, i, m, 0);
    return 0;
}

int bbs_box_add(struct bbs_box *b, sbx_bbs_msg *m)
{
    if (!b->ready || b->n >= BBS_MSGS || !b->next)
        return -1;
    m->number = b->next;
    b->next = b->next == 65535 ? 0 : (uint16_t)(b->next + 1);
    m->from[sizeof m->from - 1] = 0;
    m->to[sizeof m->to - 1] = 0;
    m->subject[sizeof m->subject - 1] = 0;
    m->body[sizeof m->body - 1] = 0;
    box_insert(b, b->n, m, 1);          /* the newest: last */
    return b->n - 1;
}

int bbs_box_remove(struct bbs_box *b, int i)
{
    if (i < 0 || i >= b->n || b->n_del >= BBS_DELS)
        return -1;
    b->del[b->n_del++] = b->msg[i].number;
    box_cut(b, i);
    return 0;
}

int bbs_box_set_read(struct bbs_box *b, int i)
{
    if (i < 0 || i >= b->n)
        return -1;
    if (!b->msg[i].read) {
        b->msg[i].read = 1;
        b->dirty[i] = 1;
    }
    return 0;
}

int bbs_box_take_write(struct bbs_box *b, sbx_bbs_msg *out)
{
    for (int i = 0; i < b->n; i++)
        if (b->dirty[i]) {
            b->dirty[i] = 0;
            *out = b->msg[i];
            return 1;
        }
    return 0;
}

int bbs_box_take_delete(struct bbs_box *b, uint16_t *number)
{
    if (!b->n_del)
        return 0;
    *number = b->del[0];
    memmove(&b->del[0], &b->del[1], (unsigned)(b->n_del - 1) * sizeof b->del[0]);
    b->n_del--;
    return 1;
}

void bbs_box_retry(struct bbs_box *b, uint16_t number)
{
    int i = bbs_box_find(b, number);

    if (i >= 0)
        b->dirty[i] = 1;
}

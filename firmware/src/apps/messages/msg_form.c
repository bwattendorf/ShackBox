/* MESSAGES.BIN's pure parts: see msg_form.h */
#include "lib.h"
#include "msg_form.h"

#define ICS_MARK "ICS-213 GENERAL MESSAGE"    /* ics213_text.rs START */
#define DRAFT_MAGIC "SBXMSG1"

static int printable(int c)
{
    return (unsigned char)c >= 0x20 && (unsigned char)c < 0x7F;
}

/* @data[0..] begins with @p (both as far as they go; @p NUL-terminated) */
static int starts_with(const char *data, int len, const char *p)
{
    int i = 0;

    for (; p[i]; i++)
        if (i >= len || data[i] != p[i])
            return 0;
    return 1;
}

/* the first line of @data (to a newline or the end), its printable length */
static int first_line(const char *data, int len, int *n)
{
    int i = 0;

    while (i < len && data[i] != '\n' && data[i] != '\r')
        i++;
    *n = i;
    return i;
}

enum msg_kind msg_kind_of(const char *data, int len)
{
    int n;

    if (!data || len <= 0)
        return MSG_KIND_NONE;
    if (starts_with(data, len, ICS_MARK))
        return MSG_KIND_ICS;
    first_line(data, len, &n);
    for (int i = 0; i < n; i++)      /* a printable first line: a radiogram */
        if (printable(data[i]) && data[i] != ' ')
            return MSG_KIND_RG;
    return MSG_KIND_NONE;
}

/* copy @src (@slen) into @out (@cap), printable only, NUL-terminated */
static void copy_clean(const char *src, int slen, char *out, int cap)
{
    int at = 0;

    for (int i = 0; i < slen && at < cap - 1; i++)
        if (printable(src[i]))
            out[at++] = src[i];
    if (cap > 0)
        out[at] = 0;
}

/* the value after "LABEL:" on a line that begins with it, within @data;
 * its start and length, or 0 if no such line */
static const char *ics_value(const char *data, int len, const char *label, int *vn)
{
    int ll = (int)strlen(label);

    for (int i = 0; i < len;) {
        int s = i, e;

        while (i < len && data[i] != '\n')
            i++;
        e = i;
        if (i < len)
            i++;
        if (e - s > ll && starts_with(data + s, e - s, label)) {
            int v = s + ll;

            while (v < e && data[v] == ' ')
                v++;
            *vn = e - v;
            return data + v;
        }
    }
    return 0;
}

void msg_label(enum msg_kind kind, const char *data, int len, char *out, int cap)
{
    const char *v;
    int vn, n;

    if (cap <= 0)
        return;
    out[0] = 0;
    if (!data)
        len = 0;
    if (kind == MSG_KIND_ICS) {
        if ((v = ics_value(data, len, "SUBJECT:", &vn)) && vn > 0)
            copy_clean(v, vn, out, cap);
        else if ((v = ics_value(data, len, "TO NAME:", &vn)) && vn > 0)
            copy_clean(v, vn, out, cap);
        else
            copy_clean("ICS-213", 7, out, cap);
    } else if (kind == MSG_KIND_RG) {
        first_line(data, len, &n);
        copy_clean(data, n, out, cap);     /* "NR 207 TEST W ..." */
    }
    if (!out[0])
        copy_clean("(empty)", 7, out, cap);
}

void msg_name(unsigned n, char *out)
{
    format(out, 13, "MSG%05u.TXT", n % 100000u);
}

int msg_num_of(const char *name)
{
    int v = 0;

    if (!name || name[0] != 'M' || name[1] != 'S' || name[2] != 'G')
        return -1;
    for (int i = 3; i < 8; i++) {
        if (name[i] < '0' || name[i] > '9')
            return -1;
        v = v * 10 + (name[i] - '0');
    }
    if (name[8] != '.' || name[9] != 'T' || name[10] != 'X' || name[11] != 'T' || name[12])
        return -1;
    return v;
}

/* ----- the draft file ----- */

static const char *kind_tag(enum msg_kind k)
{
    return k == MSG_KIND_ICS ? "ICS" : k == MSG_KIND_RG ? "RG" : 0;
}

/* @s encoded into @out at *@at (@cap): '\\' as "\\\\", '\n' as "\\n",
 * other printable as itself, the rest dropped. 0, or -1 if it does not
 * fit (leaving *@at as it was). */
static int encode(char *out, int cap, int *at, const char *s)
{
    int a = *at;

    for (; *s; s++) {
        char e[2];
        int n;

        if (*s == '\\') {
            e[0] = '\\';
            e[1] = '\\';
            n = 2;
        } else if (*s == '\n') {
            e[0] = '\\';
            e[1] = 'n';
            n = 2;
        } else if (printable((unsigned char)*s)) {
            e[0] = *s;
            n = 1;
        } else {
            continue;
        }
        if (a + n > cap)
            return -1;
        for (int i = 0; i < n; i++)
            out[a++] = e[i];
    }
    *at = a;
    return 0;
}

int msg_draft_build(enum msg_kind kind, const struct msg_pair *p, int n, char *out, int cap)
{
    const char *tag = kind_tag(kind);
    int at;

    if (!tag || cap <= 0)
        return -1;
    at = format(out, cap, "%s\nK=%s\n", DRAFT_MAGIC, tag);
    if (at < 0 || at >= cap)
        return -1;
    for (int i = 0; i < n; i++) {
        int head;

        if (!p[i].val || !p[i].val[0])
            continue;
        head = format(out + at, cap - at, "F%u=", p[i].field);
        if (head < 0 || at + head >= cap)
            return -1;
        at += head;
        if (encode(out, cap - 1, &at, p[i].val))    /* keep room for '\n' */
            return -1;
        if (at + 1 >= cap)
            return -1;
        out[at++] = '\n';
    }
    out[at] = 0;
    return at;
}

/* a FIELD=value line (@line, @len) decoded: *@field and @val (NUL-
 * terminated, at most MSG_VAL_MAX) set, 1 on success, 0 if it is not a
 * valid field line or the value is too long */
static int decode_line(const char *line, int len, uint8_t *field, char *val)
{
    int f = 0, i = 1, at = 0;

    if (len < 3 || line[0] != 'F' || line[1] < '0' || line[1] > '9')
        return 0;
    while (i < len && line[i] >= '0' && line[i] <= '9') {
        f = f * 10 + (line[i] - '0');
        if (f > 255)
            return 0;
        i++;
    }
    if (i >= len || line[i] != '=')
        return 0;
    i++;
    for (; i < len; i++) {
        char c = line[i];

        if (c == '\\' && i + 1 < len) {
            char d = line[++i];

            c = d == 'n' ? '\n' : d;    /* "\\" -> '\\', "\n" -> newline, else the char */
        }
        if (at >= MSG_VAL_MAX)
            return 0;
        val[at++] = c;
    }
    val[at] = 0;
    *field = (uint8_t)f;
    return 1;
}

int msg_draft_read(const char *data, int len, enum msg_kind *kind,
                   void (*set)(void *ctx, uint8_t field, const char *val), void *ctx)
{
    static char val[MSG_VAL_MAX + 1];
    enum msg_kind k = MSG_KIND_NONE;
    int i = 0, magic = 0;

    *kind = MSG_KIND_NONE;
    if (!data)
        return -1;
    while (i < len) {
        int s = i, e;

        while (i < len && data[i] != '\n')
            i++;
        e = i;
        while (e > s && data[e - 1] == '\r')
            e--;
        if (i < len)
            i++;
        if (!magic) {
            if (e - s != (int)strlen(DRAFT_MAGIC) || !starts_with(data + s, e - s, DRAFT_MAGIC))
                return -1;
            magic = 1;
            continue;
        }
        if (e - s == 5 && starts_with(data + s, e - s, "K=ICS")) {
            k = MSG_KIND_ICS;
        } else if (e - s == 4 && starts_with(data + s, e - s, "K=RG")) {
            k = MSG_KIND_RG;
        } else if (k != MSG_KIND_NONE && set) {
            uint8_t f;

            if (decode_line(data + s, e - s, &f, val))
                set(ctx, f, val);
        }
    }
    if (k == MSG_KIND_NONE)
        return -1;
    *kind = k;
    return 0;
}

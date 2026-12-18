/* The BBS's commands over a packet link: see bbs_cmd.h */
#include "bbs_cmd.h"
#include "lib.h"

struct out {
    char *p;
    int n, size;
};

static void out_s(struct out *o, const char *s)
{
    while (*s && o->n < o->size)
        o->p[o->n++] = *s++;
}

static void out_f(struct out *o, const char *fmt, ...)
{
    char t[128];
    va_list ap;

    va_start(ap, fmt);
    vformat(t, sizeof t, fmt, ap);
    va_end(ap);
    out_s(o, t);
}

static int cmd_up(int ch)
{
    return ch >= 'a' && ch <= 'z' ? ch - 32 : ch;
}

/* @s's call without its SSID, upper case, into @out (10): 0, or -1 if it
 * is not 1..6 letters and digits (an SSID 0..15 allowed after) */
static int base_call(const char *s, char *out)
{
    int n = 0;

    while (*s == ' ')
        s++;
    for (; s[n] && s[n] != '-' && s[n] != ' '; n++) {
        if (n >= 6 || !((s[n] >= 'A' && s[n] <= 'Z') || (s[n] >= 'a' && s[n] <= 'z') ||
                        (s[n] >= '0' && s[n] <= '9')))
            return -1;
        out[n] = (char)cmd_up(s[n]);
    }
    out[n] = 0;
    if (!n)
        return -1;
    if (s[n] == '-') {
        int k = n + 1, v = 0;

        if (!s[k])
            return -1;
        for (; s[k] && s[k] != ' '; k++) {
            if (s[k] < '0' || s[k] > '9' || (v = v * 10 + s[k] - '0') > 15)
                return -1;
        }
    }
    return 0;
}

static int same(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (cmd_up(*a) != cmd_up(*b))
            return 0;
    return *a == *b;
}

static int is_owner(const struct bbs_cmd *c)
{
    return c->owner[0] && same(c->caller, c->owner);
}

static int may_see(const struct bbs_cmd *c, const sbx_bbs_msg *m)
{
    return is_owner(c) || same(m->to, c->caller) || same(m->from, c->caller) || same(m->to, "ALL");
}

static int for_caller(const struct bbs_cmd *c, const sbx_bbs_msg *m)
{
    return same(m->to, c->caller);
}

/* message @number as the caller may see it: its index and *@m, or -1 */
static int find(struct bbs_cmd *c, unsigned number, sbx_bbs_msg *m)
{
    int n = c->ops->count(c->ops->ctx);

    for (int i = 0; i < n; i++)
        if (!c->ops->load(c->ops->ctx, i, m) && m->number == number)
            return may_see(c, m) ? i : -1;
    return -1;
}

static void prompt(struct bbs_cmd *c, struct out *o)
{
    out_f(o, "%s>\r", c->call);
}

static void help(struct out *o)
{
    out_s(o, "L list, R n read, S call send, K n kill, B bye, H help\r");
}

static void list(struct bbs_cmd *c, struct out *o)
{
    static sbx_bbs_msg m;               /* one task (the aprs task's link): kept off the stack */
    int n = c->ops->count(c->ops->ctx), shown = 0, first;

    /* the newest BBS_CMD_LIST the caller may see */
    for (first = n - 1; first >= 0; first--)
        if (!c->ops->load(c->ops->ctx, first, &m) && may_see(c, &m) && ++shown >= BBS_CMD_LIST)
            break;
    if (first < 0)
        first = 0;
    shown = 0;
    for (int i = first; i < n; i++) {
        if (c->ops->load(c->ops->ctx, i, &m) || !may_see(c, &m))
            continue;
        m.from[sizeof m.from - 1] = m.to[sizeof m.to - 1] = m.subject[sizeof m.subject - 1] = 0;
        out_f(o, "%u %c %s > %s %s\r", (unsigned)m.number, for_caller(c, &m) && !m.read ? 'N' : ' ',
             m.from, m.to, m.subject);
        shown++;
    }
    if (!shown)
        out_s(o, "No messages\r");
}

static int number_of(const char *s, unsigned *out)
{
    unsigned v = 0;
    int k = 0;

    while (*s == ' ')
        s++;
    for (; s[k] >= '0' && s[k] <= '9'; k++)
        if ((v = v * 10 + (unsigned)(s[k] - '0')) > 65535)
            return -1;
    while (s[k] == ' ')
        k++;
    if (!k || s[k] || !v)
        return -1;
    *out = v;
    return 0;
}

static void read_msg(struct bbs_cmd *c, struct out *o, const char *arg)
{
    static sbx_bbs_msg m;
    unsigned number;
    int i;

    if (number_of(arg, &number)) {
        out_s(o, "R n: read message n\r");
        return;
    }
    if ((i = find(c, number, &m)) < 0) {
        out_f(o, "No message %u\r", number);
        return;
    }
    m.from[sizeof m.from - 1] = m.to[sizeof m.to - 1] = m.subject[sizeof m.subject - 1] = 0;
    m.body[sizeof m.body - 1] = 0;
    out_f(o, "Msg %u\rFrom: %s\rTo: %s\rSubject: %s\r\r", number, m.from, m.to, m.subject);
    out_s(o, m.body);
    if (m.body[0] && m.body[strlen(m.body) - 1] != '\r')
        out_s(o, "\r");
    if (for_caller(c, &m) && !m.read)
        c->ops->set_read(c->ops->ctx, i);
}

static void kill_msg(struct bbs_cmd *c, struct out *o, const char *arg)
{
    static sbx_bbs_msg m;
    unsigned number;
    int i;

    if (number_of(arg, &number)) {
        out_s(o, "K n: kill message n\r");
        return;
    }
    if ((i = find(c, number, &m)) < 0) {
        out_f(o, "No message %u\r", number);
        return;
    }
    if (!is_owner(c) && !for_caller(c, &m) && !same(m.from, c->caller)) {
        out_f(o, "Not yours: %u\r", number);
        return;
    }
    if (c->ops->remove(c->ops->ctx, i))
        out_s(o, "Not killed: try again later\r");
    else
        out_f(o, "Message %u killed\r", number);
}

static void send_msg(struct bbs_cmd *c, struct out *o, const char *arg)
{
    char to[10];

    while (*arg == ' ')
        arg++;
    if (same(arg, "ALL")) {
        memcpy(to, "ALL", 4);
    } else if (base_call(arg, to)) {
        out_s(o, "S call: send a message to call (or ALL)\r");
        return;
    }
    memset(&c->draft, 0, sizeof c->draft);
    memcpy(c->draft.from, c->caller, sizeof c->draft.from);
    memcpy(c->draft.to, to, sizeof c->draft.to);
    c->state = BBS_CMD_SUBJECT;
    out_s(o, "Subject:\r");
}

static void body_line(struct bbs_cmd *c, struct out *o)
{
    int k = (int)strlen(c->draft.body);

    if (same(c->line, "/EX")) {
        c->state = BBS_CMD_READY;
        if (c->ops->add(c->ops->ctx, &c->draft))
            out_s(o, "Mailbox full: not saved\r");
        else
            out_f(o, "Message %u saved\r", (unsigned)c->draft.number);
        prompt(c, o);
        return;
    }
    for (int i = 0; i < c->n && k < (int)sizeof c->draft.body - 2; i++)
        c->draft.body[k++] = c->line[i];
    if (k < (int)sizeof c->draft.body - 1)
        c->draft.body[k++] = '\r';
    c->draft.body[k] = 0;
}

static void command(struct bbs_cmd *c, struct out *o)
{
    const char *s = c->line, *arg;
    int ch;

    while (*s == ' ')
        s++;
    ch = cmd_up(*s);
    arg = s + (*s ? 1 : 0);
    if (!*s) {
        prompt(c, o);
        return;
    }
    if (*arg && *arg != ' ') {          /* one letter, then a space or nothing */
        out_f(o, "? %s: H for help\r", s);
        prompt(c, o);
        return;
    }
    switch (ch) {
    case 'L': list(c, o); break;
    case 'R': read_msg(c, o, arg); break;
    case 'K': kill_msg(c, o, arg); break;
    case 'S': send_msg(c, o, arg); if (c->state == BBS_CMD_SUBJECT) return; break;
    case 'H': case '?': help(o); break;
    case 'B':
        out_f(o, "73 de %s\r", c->call);
        c->state = BBS_CMD_BYE;
        return;
    default: out_f(o, "? %s: H for help\r", s); break;
    }
    prompt(c, o);
}

static void line_done(struct bbs_cmd *c, struct out *o)
{
    c->line[c->n] = 0;
    switch (c->state) {
    case BBS_CMD_SUBJECT:
        memcpy(c->draft.subject, c->line, (unsigned)(c->n < 40 ? c->n : 40));
        c->draft.subject[40] = 0;
        c->state = BBS_CMD_BODY;
        out_s(o, "The text; /EX alone on a line ends it\r");
        break;
    case BBS_CMD_BODY:
        body_line(c, o);
        break;
    case BBS_CMD_READY:
        command(c, o);
        break;
    }
    c->n = 0;
}

int bbs_cmd_begin(struct bbs_cmd *c, const sbx_bbs_store_ops *ops, const char *caller,
                  const char *call, const char *owner, char *out, int size)
{
    static sbx_bbs_msg m;
    struct out o = { out, 0, size };
    int n, mine = 0, all = 0;

    memset(c, 0, sizeof *c);
    c->ops = ops;
    if (base_call(caller ? caller : "", c->caller))
        memcpy(c->caller, "?", 2);
    for (n = 0; call && call[n] && n < (int)sizeof c->call - 1; n++)
        c->call[n] = (char)cmd_up(call[n]);
    if (!owner || base_call(owner, c->owner))
        c->owner[0] = 0;
    n = ops->count(ops->ctx);
    for (int i = 0; i < n; i++) {
        if (ops->load(ops->ctx, i, &m) || !may_see(c, &m))
            continue;
        all++;
        mine += for_caller(c, &m) && !m.read;
    }
    out_f(&o, "ShackBox BBS %s\rHello %s. %d new for you, %d messages.\r", c->call, c->caller, mine, all);
    help(&o);
    prompt(c, &o);
    return o.n;
}

int bbs_cmd_input(struct bbs_cmd *c, const char *in, int n, char *out, int size)
{
    struct out o = { out, 0, size };

    for (int i = 0; i < n && c->state != BBS_CMD_BYE; i++) {
        char ch = in[i];

        if (ch == '\r' || ch == '\n') {
            if (ch == '\n' && c->cr) {  /* CR LF: one line */
                c->cr = 0;
                continue;
            }
            c->cr = ch == '\r';
            line_done(c, &o);
            continue;
        }
        c->cr = 0;
        if (ch == '\t')
            ch = ' ';
        if (ch < ' ' || ch > '~')
            continue;
        if (c->n < BBS_CMD_LINE)
            c->line[c->n++] = ch;
    }
    return o.n;
}

int bbs_cmd_bye(const struct bbs_cmd *c)
{
    return c->state == BBS_CMD_BYE;
}

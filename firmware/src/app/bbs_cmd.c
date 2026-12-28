/* The BBS's commands over a packet link: see bbs_cmd.h */
#include "bbs_cmd.h"
#include "lib.h"
#include "sd_paths.h"

#define out bbs_out
#define out_s bbs_out_s
#define out_f bbs_out_f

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

/* to a topic or ALL, not a station: every call sign has a digit */
static int bulletin(const char *to)
{
    for (; *to; to++)
        if (*to >= '0' && *to <= '9')
            return 0;
    return 1;
}

static int may_see(const struct bbs_cmd *c, const sbx_bbs_msg *m)
{
    return is_owner(c) || same(m->to, c->caller) || same(m->from, c->caller) || bulletin(m->to);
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
    out_s(o, "L list, R n read, S call send, K n kill, G games, W files, J heard, B bye, H help\r");
}

static void long_help(struct out *o)
{
    out_s(o, "MAIL  L list (LM mine, LN new, LB bulletins, L n the last n)\r"
             "      R n read, RM my next new one; K n kill, KM my read ones\r"
             "      S call send, SR n reply, SB topic bulletin; /EX ends the text\r"
             "MORE  G games, W files, D n file n, J heard, U last callers\r"
             "      T talk to the operator, I info, V version, B bye\r");
}

enum { SEE_ALL, SEE_MINE, SEE_NEW, SEE_BULL };

static int listed(const struct bbs_cmd *c, const sbx_bbs_msg *m, int which)
{
    return which == SEE_ALL ? may_see(c, m) : which == SEE_BULL ? bulletin(m->to)
           : for_caller(c, m) && (which == SEE_MINE || !m->read);
}

static void list(struct bbs_cmd *c, struct out *o, int which, unsigned most)
{
    static sbx_bbs_msg m;               /* one task (the aprs task's link): kept off the stack */
    int n = c->ops->count(c->ops->ctx), first;
    unsigned shown = 0;

    /* the newest @most the caller may see */
    for (first = n - 1; first >= 0; first--)
        if (!c->ops->load(c->ops->ctx, first, &m) && listed(c, &m, which) && ++shown >= most)
            break;
    if (first < 0)
        first = 0;
    shown = 0;
    for (int i = first; i < n; i++) {
        if (c->ops->load(c->ops->ctx, i, &m) || !listed(c, &m, which))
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
        out_s(o, "R n: read message n; RM: my next new one\r");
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
    c->last = (uint16_t)number;
    if (for_caller(c, &m) && !m.read)
        c->ops->set_read(c->ops->ctx, i);
}

/* RM: the caller's oldest new one, and how many more */
static void read_new(struct bbs_cmd *c, struct out *o)
{
    static sbx_bbs_msg m;
    int n = c->ops->count(c->ops->ctx), more = 0;
    unsigned number = 0;
    char t[8];

    for (int i = 0; i < n; i++)
        if (!c->ops->load(c->ops->ctx, i, &m) && for_caller(c, &m) && !m.read) {
            if (!number)
                number = m.number;
            else
                more++;
        }
    if (!number) {
        out_s(o, "No new mail for you\r");
        return;
    }
    format(t, sizeof t, "%u", number);
    read_msg(c, o, t);
    if (more)
        out_f(o, "-- %d more new: RM\r", more);
}

/* KM: the caller's mail that is read */
static void kill_mine(struct bbs_cmd *c, struct out *o)
{
    static sbx_bbs_msg m;
    int gone = 0, left = 0;

    for (int i = c->ops->count(c->ops->ctx) - 1; i >= 0; i--)
        if (!c->ops->load(c->ops->ctx, i, &m) && for_caller(c, &m) && m.read) {
            if (c->ops->remove(c->ops->ctx, i))
                left++;
            else
                gone++;
        }
    out_f(o, left ? "%d killed, %d not: KM again later\r" : "%d killed\r", gone, left);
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

static void draft(struct bbs_cmd *c, const char *to)
{
    memset(&c->draft, 0, sizeof c->draft);
    memcpy(c->draft.from, c->caller, sizeof c->draft.from);
    for (int i = 0; to[i] && i < (int)sizeof c->draft.to - 1; i++)
        c->draft.to[i] = (char)cmd_up(to[i]);
}

static void send_msg(struct bbs_cmd *c, struct out *o, const char *arg)
{
    char to[10];

    while (*arg == ' ')
        arg++;
    if (same(arg, "ALL")) {
        memcpy(to, "ALL", 4);
    } else if (base_call(arg, to) || bulletin(to)) {
        out_s(o, "S call: send a message to call (or ALL); SB topic: a bulletin\r");
        return;
    }
    draft(c, to);
    c->state = BBS_CMD_SUBJECT;
    out_s(o, "Subject:\r");
}

static void send_bulletin(struct bbs_cmd *c, struct out *o, const char *arg)
{
    char to[10];

    if (base_call(*arg ? arg : "ALL", to) || !bulletin(to)) {
        out_s(o, "SB topic: a bulletin for all to read; the topic up to 6 letters (ALL, SALE, NET)\r");
        return;
    }
    draft(c, to);
    c->state = BBS_CMD_SUBJECT;
    out_s(o, "Subject:\r");
}

static void reply_to(struct bbs_cmd *c, struct out *o, const char *arg)
{
    static sbx_bbs_msg m;
    unsigned number = c->last;
    const char *s;

    if ((*arg && number_of(arg, &number)) || !number) {
        out_s(o, "SR n: reply to message n\r");
        return;
    }
    if (find(c, number, &m) < 0) {
        out_f(o, "No message %u\r", number);
        return;
    }
    m.from[sizeof m.from - 1] = m.subject[sizeof m.subject - 1] = 0;
    s = m.subject;
    if (cmd_up(s[0]) == 'R' && cmd_up(s[1]) == 'E' && s[2] == ':')
        s += s[3] == ' ' ? 4 : 3;
    draft(c, m.from);
    format(c->draft.subject, sizeof c->draft.subject, "Re: %s", s);
    c->state = BBS_CMD_BODY;
    out_f(o, "To %s, %s\rThe text; /EX alone on a line ends it\r", c->draft.to, c->draft.subject);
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

/* ------------------------------------------------------------ the card's: games, files, info */

enum { W_FILES = 1, W_FILE, W_GAMES, W_GAME, W_INFO };

static void drop_file(struct bbs_cmd *c)
{
    if (c->file && c->io)
        c->io->gone(c->file);
    c->file = 0;
}

/* back to the commands */
static void cmd_ready(struct bbs_cmd *c, struct out *o)
{
    drop_file(c);
    c->state = BBS_CMD_READY;
    if (!c->ended)
        prompt(c, o);
}

static void load_file(struct bbs_cmd *c, struct out *o, const char *name, uint32_t size)
{
    uint32_t room = (size + 511) & ~511u;

    if (!size || size > 32768 || !(c->file = c->io->mem(room)) || c->io->ask(BBS_IO_READ, name, c->file, room)) {
        out_f(o, "%s: not now\r", name);
        cmd_ready(c, o);
        return;
    }
    c->state = BBS_CMD_LOADING;
}

static void ask_card(struct bbs_cmd *c, struct out *o, int what, const char *arg)
{
    if (!c->io) {
        out_s(o, "Not here\r");
        return;
    }
    format(c->arg, sizeof c->arg, "%s", arg);
    c->what = (uint8_t)what;
    if (what == W_INFO) {
        load_file(c, o, BBS_INFO_FILE, 4096);
    } else if (c->io->ask(BBS_IO_LIST, what >= W_GAMES ? "Z3" : "TXT", c->files, BBS_FILES)) {
        out_s(o, "The card is busy: again in a moment\r");
    } else {
        c->state = BBS_CMD_LISTING;
    }
}

/* the files for callers: not the mail's own, not I's */
static int for_callers(const char *name)
{
    static const char msg[] = "MSG";
    int k = 0, digits = 0;

    if (same(name, BBS_INFO_FILE))
        return 0;
    while (k < 3 && cmd_up(name[k]) == msg[k])
        k++;
    for (; k >= 3 && name[k] >= '0' && name[k] <= '9'; k++)
        digits++;
    return !(digits == 5 && name[k] == '.');
}

static void files_known(struct bbs_cmd *c, struct out *o, int n)
{
    int k = 0;
    unsigned v;

    if (n < 0)
        n = 0;                          /* no card, no folder: the built-in games all the same */
    for (int i = 0; i < n; i++)
        if (c->what >= W_GAMES || for_callers(c->files[i].name))
            c->files[k++] = c->files[i];
    n = k;
    if (c->what == W_GAMES) {
        bbs_game_menu(c->files, n, o);
    } else if (c->what == W_GAME) {
        int r = bbs_game_start(&c->game, c->io, c->arg, c->files, n, c->caller, c->width);

        if (!r) {
            c->state = BBS_CMD_GAME;
            return;
        }
        out_s(o, r == -1 ? "No such game: G lists them\r" : "No room for it now: again later\r");
    } else if (c->what == W_FILES) {
        for (int i = 0; i < n; i++)
            out_f(o, "%2d %s %lu\r", i + 1, c->files[i].name, (unsigned long)c->files[i].size);
        out_s(o, n ? "D n reads file n\r" : "No files\r");
    } else {
        for (int i = 0; i < n; i++)
            if (same(c->arg, c->files[i].name) || (!number_of(c->arg, &v) && v == (unsigned)i + 1)) {
                load_file(c, o, c->files[i].name, c->files[i].size);
                return;
            }
        out_s(o, "D n: file n; W lists them\r");
    }
    cmd_ready(c, o);
}

static void lines(struct out *o, int (*get)(int i, char *out, int size), const char *nothing)
{
    char t[72];
    int i = 0;

    for (; i < 24 && !get(i, t, sizeof t); i++)
        out_f(o, "%s\r", t);
    if (!i)
        out_s(o, nothing);
}

int bbs_cmd_busy(const struct bbs_cmd *c)
{
    return c->state == BBS_CMD_LISTING || c->state == BBS_CMD_LOADING || c->state == BBS_CMD_FILE ||
           (c->state == BBS_CMD_GAME && !bbs_game_wants(&c->game));
}

void bbs_cmd_io(struct bbs_cmd *c, const struct bbs_io *io, int width)
{
    c->io = io;
    c->width = (uint8_t)width;
}

int bbs_cmd_poll(struct bbs_cmd *c, char *out, int size)
{
    struct out o = { out, 0, size };
    int r;

    switch (c->state) {
    case BBS_CMD_LISTING:
        if ((r = c->io->done()) == BBS_IO_BUSY)
            break;
        if (c->ended)
            cmd_ready(c, &o);
        else
            files_known(c, &o, r);
        break;
    case BBS_CMD_LOADING:
        if ((r = c->io->done()) == BBS_IO_BUSY)
            break;
        if (r <= 0 || c->ended) {
            if (!c->ended)
                out_f(&o, c->what == W_INFO ? "ShackBox on an IC-705, the station of %s\r" : "%s: not read\r",
                      c->what == W_INFO ? c->owner[0] ? c->owner : c->call : c->arg);
            cmd_ready(c, &o);
            break;
        }
        c->file_n = r;
        c->file_at = 0;
        c->state = BBS_CMD_FILE;
        break;
    case BBS_CMD_FILE:
        for (; !c->ended && c->file_at < c->file_n && o.n < size - 64; c->file_at++) {
            char ch = c->file[c->file_at];

            if (ch == '\n')             /* CR LF, LF and CR all end a line */
                ch = c->file_at && c->file[c->file_at - 1] == '\r' ? 0 : '\r';
            if (ch == '\r' || (ch >= ' ' && ch <= '~'))
                o.p[o.n++] = ch;
        }
        if (c->ended || c->file_at >= c->file_n) {
            if (o.n && o.p[o.n - 1] != '\r')
                out_s(&o, "\r");
            cmd_ready(c, &o);
        }
        break;
    case BBS_CMD_GAME:
        bbs_game_poll(&c->game, &o);
        if (!bbs_game_on(&c->game))
            cmd_ready(c, &o);
        break;
    }
    return o.n;
}

void bbs_cmd_end(struct bbs_cmd *c)
{
    c->ended = 1;
    if (c->state == BBS_CMD_GAME)
        bbs_game_leave(&c->game);
    else if (!bbs_cmd_busy(c))
        c->state = BBS_CMD_READY;
}

int bbs_cmd_over(const struct bbs_cmd *c)
{
    return !bbs_cmd_busy(c) && c->state != BBS_CMD_GAME;
}

/* ------------------------------------------------------------ a command */

enum { C_L, C_LM, C_LN, C_LB, C_R, C_RM, C_S, C_SB, C_SR, C_K, C_KM, C_G, C_W, C_D, C_J, C_U, C_T, C_I, C_V, C_H,
       C_HL, C_B };
static const struct { char name[6]; uint8_t id; } cmd_names[] = {
    { "L", C_L }, { "LIST", C_L }, { "LM", C_LM }, { "LN", C_LN }, { "LB", C_LB }, { "R", C_R }, { "READ", C_R },
    { "RM", C_RM }, { "S", C_S }, { "SP", C_S }, { "SEND", C_S }, { "SB", C_SB }, { "SR", C_SR }, { "REPLY", C_SR },
    { "K", C_K }, { "KILL", C_K }, { "KM", C_KM }, { "G", C_G }, { "GAME", C_G }, { "GAMES", C_G }, { "W", C_W },
    { "FILES", C_W }, { "D", C_D }, { "J", C_J }, { "MH", C_J }, { "HEARD", C_J }, { "U", C_U }, { "USERS", C_U },
    { "T", C_T }, { "TALK", C_T }, { "I", C_I }, { "INFO", C_I }, { "V", C_V }, { "H", C_H }, { "?", C_H },
    { "HELP", C_HL }, { "HL", C_HL }, { "B", C_B }, { "BYE", C_B }, { "QUIT", C_B },
};

static void command(struct bbs_cmd *c, struct out *o)
{
    const char *s = c->line, *arg;
    char word[6];
    unsigned most = BBS_CMD_LIST;
    int n = 0, id = -1;

    while (*s == ' ')
        s++;
    if (!*s) {
        prompt(c, o);
        return;
    }
    for (arg = s; cmd_up(*arg) >= 'A' && cmd_up(*arg) <= 'Z'; arg++)
        if (n < (int)sizeof word)
            word[n++] = *arg;
    if (!n && *arg == '?')
        word[n++] = *arg++;
    if (n < (int)sizeof word) {
        word[n] = 0;
        for (int i = 0; i < (int)(sizeof cmd_names / sizeof cmd_names[0]); i++)
            if (same(word, cmd_names[i].name))
                id = cmd_names[i].id;
    }
    if (*arg && *arg != ' ' && !(*arg >= '0' && *arg <= '9'))
        id = -1;                        /* "L/": not a command */
    while (*arg == ' ')
        arg++;
    switch (id) {
    case C_L:
        if (number_of(arg, &most) || most > 24)
            most = BBS_CMD_LIST;
        list(c, o, SEE_ALL, most);
        break;
    case C_LM: list(c, o, SEE_MINE, 24); break;
    case C_LN: list(c, o, SEE_NEW, 24); break;
    case C_LB: list(c, o, SEE_BULL, 24); break;
    case C_R: read_msg(c, o, arg); break;
    case C_RM: read_new(c, o); break;
    case C_K: kill_msg(c, o, arg); break;
    case C_KM: kill_mine(c, o); break;
    case C_S: send_msg(c, o, arg); break;
    case C_SB: send_bulletin(c, o, arg); break;
    case C_SR: reply_to(c, o, arg); break;
    case C_G: ask_card(c, o, *arg ? W_GAME : W_GAMES, arg); break;
    case C_W: ask_card(c, o, W_FILES, ""); break;
    case C_D: ask_card(c, o, W_FILE, arg); break;
    case C_I: ask_card(c, o, W_INFO, ""); break;
    case C_J:
        if (c->io)
            lines(o, c->io->heard, "Nothing heard yet\r");
        break;
    case C_U:
        if (c->io)
            lines(o, c->io->users, "Nobody before you\r");
        break;
    case C_T:
        if (c->io) {
            c->state = BBS_CMD_TALK;
            out_s(o, "Your lines go to the operator's screen; /Q ends it\r");
        }
        break;
    case C_V: out_s(o, "ShackBox BBS, github.com/bwattendorf/ShackBox\r"); break;
    case C_H: help(o); break;
    case C_HL: long_help(o); break;
    case C_B:
        out_f(o, "73 de %s\r", c->call);
        c->state = BBS_CMD_BYE;
        return;
    default: out_f(o, "? %s: H for help\r", s); break;
    }
    if (c->state == BBS_CMD_READY)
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
    case BBS_CMD_TALK:
        if (same(c->line, "/Q"))
            cmd_ready(c, o);
        else if (c->n)
            c->io->talk(c->line);
        break;
    case BBS_CMD_GAME:
        if (bbs_game_wants(&c->game))
            bbs_game_line(&c->game, c->line, o);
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

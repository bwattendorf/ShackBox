/* bbs_cmd: the BBS's commands over a packet link (app/bbs_cmd.c) on the
 * mailbox (bbs_msg.c's, as the store bbs.c gives): the welcome, L(ist),
 * R(ead) n, S(end) call with a subject and body ended by /EX, K(ill) n,
 * B(ye), H(elp), the longer ones (LM, LN, LB, RM, KM, SB, SR); what a caller may see and kill (their own mail, mail
 * they sent, ALL; the owner everything); lines split across frames,
 * CR, LF or CR LF; long lines and bodies cut; the box full.
 * And the games (app/bbs_game.c, app/zmach.c) on a card kept here: the
 * four short ones, Zork I, II and III from card/BBS (the files in the
 * release) played, saved, left, gone on with; files damaged at every
 * place; W, D, I, J, U, T. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "../app/bbs_msg.c"
#include "../app/zmach.c"
#include "../app/bbs_game.c"
#include "../app/bbs_cmd.c"

static struct bbs_box box;

static int st_count(void *ctx) { return box.n; }
static int st_load(void *ctx, int i, sbx_bbs_msg *out)
{
    if (i < 0 || i >= box.n)
        return -1;
    *out = box.msg[i];
    return 0;
}
static int st_add(void *ctx, sbx_bbs_msg *m) { return bbs_box_add(&box, m) < 0 ? -1 : 0; }
static int st_remove(void *ctx, int i) { return bbs_box_remove(&box, i); }
static int st_set_read(void *ctx, int i) { return bbs_box_set_read(&box, i); }
static const sbx_bbs_store_ops ops = { 0, st_count, st_load, st_add, st_remove, st_set_read };

static struct bbs_cmd c;
static char out[8192];
static int n_out;

static void add_msg(const char *from, const char *to, const char *subj, const char *body)
{
    sbx_bbs_msg m;

    memset(&m, 0, sizeof m);
    memcpy(m.from, from, strlen(from) + 1);
    memcpy(m.to, to, strlen(to) + 1);
    memcpy(m.subject, subj, strlen(subj) + 1);
    memcpy(m.body, body, strlen(body) + 1);
    CHECK(bbs_box_add(&box, &m) >= 0);
}

/* @s typed (any bytes); what came back */
static const char *type(const char *s)
{
    n_out = bbs_cmd_input(&c, s, (int)strlen(s), out, sizeof out - 1);
    CHECK(n_out >= 0 && n_out < (int)sizeof out);
    out[n_out < 0 ? 0 : n_out] = 0;
    return out;
}

static int has(const char *s, const char *n)
{
    for (; *s; s++) {
        int k = 0;

        while (n[k] && s[k] == n[k])
            k++;
        if (!n[k])
            return 1;
    }
    return 0;
}

static void fresh(const char *caller)
{
    bbs_box_init(&box);
    box.ready = 1;
    add_msg("W1AW", "K1ABC", "For you", "Hello K1ABC\rSecond line\r");
    add_msg("N0CALL", "ALL", "Net tonight", "7 pm\r");
    add_msg("W1AW", "N0CALL", "Private", "Not for K1ABC\r");
    n_out = bbs_cmd_begin(&c, &ops, caller, "N0CALL-1", "N0CALL", out, sizeof out - 1);
    out[n_out < 0 ? 0 : n_out] = 0;
}

static void welcome(void)
{
    fresh("K1ABC-7");
    CHECK(has(out, "ShackBox BBS N0CALL-1"));
    CHECK(has(out, "Hello K1ABC"));
    CHECK(has(out, "1 new for you"));
    CHECK(has(out, "N0CALL-1>\r"));
    CHECK(!has(out, "\n"));             /* packet lines end in CR */
    CHECK_STR(c.caller, "K1ABC");       /* the SSID dropped */
}

static void list_read(void)
{
    fresh("K1ABC-7");
    type("L\r");
    CHECK(has(out, "1 N W1AW > K1ABC For you"));
    CHECK(has(out, "2   N0CALL > ALL Net tonight"));
    CHECK(!has(out, "Private"));        /* someone else's mail */
    type("r 1\r");                      /* case ignored */
    CHECK(has(out, "From: W1AW"));
    CHECK(has(out, "Subject: For you"));
    CHECK(has(out, "Hello K1ABC\rSecond line\r"));
    CHECK_EQ(box.msg[0].read, 1);       /* read by whom it was for */
    type("R 3\r");
    CHECK(has(out, "No message 3"));
    type("R 99\r");
    CHECK(has(out, "No message 99"));
    type("R\r");
    CHECK(has(out, "R n"));
    type("R 2\r");
    CHECK(has(out, "7 pm"));
    CHECK_EQ(box.msg[1].read, 0);       /* ALL: not marked */
    /* the owner sees all */
    fresh("N0CALL");
    type("L\r");
    CHECK(has(out, "Private") && has(out, "For you"));
    type("R 3\r");
    CHECK(has(out, "Not for K1ABC"));
}

static void send(void)
{
    fresh("K1ABC-7");
    type("S n0call\r");
    CHECK(has(out, "Subject:"));
    type("Hi there\r");
    CHECK(has(out, "/EX"));
    type("Line one\r");
    type("Line two\rLine th");         /* split across frames */
    type("ree\r");
    CHECK_EQ(box.n, 3);
    type("/ex\r");
    CHECK(has(out, "Message 4 saved"));
    CHECK_EQ(box.n, 4);
    CHECK_STR(box.msg[3].from, "K1ABC");
    CHECK_STR(box.msg[3].to, "N0CALL");
    CHECK_STR(box.msg[3].subject, "Hi there");
    CHECK_STR(box.msg[3].body, "Line one\rLine two\rLine three\r");
    CHECK_EQ(box.dirty[3], 1);          /* to the card */
    /* LF and CR LF end lines too; one line, not two, for CR LF */
    type("S ALL\nSubj\r\nBody\r\n/EX\r\n");
    CHECK_EQ(box.n, 5);
    CHECK_STR(box.msg[4].body, "Body\r");
    CHECK_STR(box.msg[4].to, "ALL");
    /* a bad call */
    type("S K1/AB+C\r");
    CHECK(has(out, "S call"));
    type("S\r");
    CHECK(has(out, "S call"));
    /* the body cut at the field */
    type("S N0CALL\rLong\r");
    for (int k = 0; k < 40; k++)
        type("0123456789012345678901234567890\r");
    type("/EX\r");
    CHECK_EQ(box.n, 6);
    CHECK(strlen(box.msg[5].body) <= sizeof box.msg[5].body - 1);
    /* the box full */
    while (box.n < BBS_MSGS)
        add_msg("W1AW", "ALL", "x", "x\r");
    type("S N0CALL\rFull\rbody\r/EX\r");
    CHECK(has(out, "not saved"));
}

static void kill(void)
{
    fresh("K1ABC-7");
    type("K 3\r");                      /* someone else's */
    CHECK(has(out, "No message 3"));
    CHECK_EQ(box.n, 3);
    type("K 2\r");                      /* ALL, not his */
    CHECK(has(out, "Not yours"));
    CHECK_EQ(box.n, 3);
    type("K 1\r");                      /* to him */
    CHECK(has(out, "Message 1 killed"));
    CHECK_EQ(box.n, 2);
    CHECK_EQ(box.n_del, 1);             /* its file goes */
    fresh("N0CALL");
    type("K 1\r");
    CHECK(has(out, "killed"));
}

static void bye_help(void)
{
    fresh("K1ABC-7");
    type("H\r");
    CHECK(has(out, "L") && has(out, "B "));
    type("?\r");
    CHECK(has(out, "R n"));
    type("XYZZY\r");
    CHECK(has(out, "H for help"));
    type("\r");                         /* an empty line: the prompt again */
    CHECK(has(out, "N0CALL-1>"));
    CHECK_EQ(bbs_cmd_bye(&c), 0);
    type("B\r");
    CHECK(has(out, "73 de N0CALL-1"));
    CHECK_EQ(bbs_cmd_bye(&c), 1);
    type("L\r");                        /* nothing after bye */
    CHECK_EQ(n_out, 0);
    /* a long line is cut, not overrun */
    fresh("K1ABC");
    for (int k = 0; k < 20; k++)
        type("LLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLLL");
    type("\r");
    CHECK(has(out, "H for help"));
    /* bytes outside printable ASCII dropped */
    type("\x01L\x7f\r");
    CHECK(has(out, "For you"));
    /* little room: the output cut, never overrun */
    fresh("K1ABC");
    {
        char small[16];

        memset(small, 0x55, sizeof small);
        CHECK(bbs_cmd_input(&c, "L\r", 2, small, 8) <= 8);
        CHECK_EQ((unsigned char)small[8], 0x55);
    }
}


/* ------------------------------------------------------------ mail, the longer commands */

static void more_mail(void)
{
    fresh("K1ABC-7");
    type("SB sale\r");
    CHECK(has(out, "Subject:"));
    type("Old rig\rWorks\r/EX\r");
    CHECK_STR(box.msg[3].to, "SALE");
    type("SB W1AW\r");                  /* a call: not a bulletin */
    CHECK(has(out, "SB topic"));
    type("S BOB\r");                    /* not a call: would be public */
    CHECK(has(out, "SB topic"));
    CHECK_EQ(c.state, BBS_CMD_READY);
    type("LB\r");
    CHECK(has(out, "SALE Old rig") && has(out, "Net tonight") && !has(out, "For you"));
    type("LM\r");
    CHECK(has(out, "For you") && !has(out, "SALE"));
    type("LN\r");
    CHECK(has(out, "1 N W1AW"));
    type("RM\r");
    CHECK(has(out, "Hello K1ABC"));
    CHECK_EQ(box.msg[0].read, 1);
    type("LN\r");
    CHECK(has(out, "No messages"));
    type("RM\r");
    CHECK(has(out, "No new mail"));
    type("SR\r");                       /* the last read */
    CHECK(has(out, "To W1AW, Re: For you"));
    type("Thanks\r/EX\r");
    CHECK_STR(box.msg[4].to, "W1AW");
    CHECK_STR(box.msg[4].subject, "Re: For you");
    CHECK_STR(box.msg[4].body, "Thanks\r");
    type("SR 3\r");                     /* someone else's */
    CHECK(has(out, "No message 3"));
    type("K 1\r");
    CHECK(has(out, "killed"));
    add_msg("W1AW", "K1ABC", "Re: x", "a\r");
    add_msg("W1AW", "K1ABC", "y", "b\r");
    type("RM\r");
    CHECK(has(out, "1 more new"));
    type("SR\r");
    CHECK(has(out, "Re: x\r") && !has(out, "Re: Re"));
    type("/EX\r");
    type("KM\r");
    CHECK(has(out, "1 killed"));
    type("LN\r");
    CHECK(has(out, " y\r"));            /* the new one stays */
    /* another station reads the bulletin, not the mail */
    n_out = bbs_cmd_begin(&c, &ops, "K9ZZZ", "N0CALL-1", "N0CALL", out, sizeof out - 1);
    type("L\r");
    CHECK(has(out, "SALE") && !has(out, "K1ABC y"));
    type("R 4\r");
    CHECK(has(out, "Works"));
    type("K 4\r");
    CHECK(has(out, "Not yours"));
    /* whole words, a number at once, the newest n */
    type("list\r");
    CHECK(has(out, "SALE"));
    type("R4\r");
    CHECK(has(out, "Works"));
    type("L 1\r");
    CHECK(has(out, "SALE") && !has(out, "Net tonight"));
    type("HL\r");
    CHECK(has(out, "SR n") && has(out, "games"));
    type("L/\r");
    CHECK(has(out, "H for help"));
    type("G\r");                        /* no card, no games: said */
    CHECK(has(out, "Not here"));
}

/* ------------------------------------------------------------ a card and its jobs */

static struct { char name[13]; uint8_t *d; int n; } sd[40];
static int n_sd, job_r, job_wait, card_off, mem_n, mem_fail, talked;
static char talk[128];

static int sd_at(const char *name)
{
    for (int i = 0; i < n_sd; i++)
        if (!strcmp(sd[i].name, name))
            return i;
    return -1;
}

static void sd_put(const char *name, const void *d, int n)
{
    int i = sd_at(name);

    if (i < 0)
        i = n_sd++;
    else
        free(sd[i].d);
    memcpy(sd[i].name, name, strlen(name) + 1);
    sd[i].d = malloc((size_t)n + 1);
    memcpy(sd[i].d, d, (size_t)n);
    sd[i].n = n;
}

static void sd_clear(void)
{
    while (n_sd)
        free(sd[--n_sd].d);
}

static int io_ask(int op, const char *name, void *buf, uint32_t n)
{
    int i = sd_at(name);

    if (job_wait)
        return -1;
    job_wait = 2;                       /* the answer after a look or two */
    job_r = -2;
    if (card_off)
        return 0;
    switch (op) {
    case BBS_IO_LIST: {
        struct bbs_file *f = buf;

        job_r = 0;
        for (int k = 0; k < n_sd && job_r < (int)n; k++) {
            const char *d = strchr(sd[k].name, '.');

            if (strcmp(d + 1, name))
                continue;
            memcpy(f[job_r].name, sd[k].name, 13);
            f[job_r++].size = (uint32_t)sd[k].n;
        }
        break;
    }
    case BBS_IO_READ:
        if (i >= 0 && (uint32_t)sd[i].n <= n) {
            memcpy(buf, sd[i].d, (size_t)sd[i].n);
            job_r = sd[i].n;
        }
        break;
    case BBS_IO_WRITE: sd_put(name, buf, (int)n); job_r = 0; break;
    default:
        if (i >= 0) {
            free(sd[i].d);
            sd[i] = sd[--n_sd];
        }
        job_r = 0;
    }
    return 0;
}

static int io_done(void)
{
    if (!job_wait || --job_wait)
        return BBS_IO_BUSY;
    return job_r;
}

static void *io_mem(uint32_t n)
{
    if (mem_fail && !--mem_fail)
        return 0;
    mem_n++;
    return malloc(n);
}
static void io_gone(void *p) { mem_n -= p != 0; free(p); }
static uint32_t seed = 77;
static uint32_t io_seed(void) { return seed; }
static int io_heard(int i, char *o, int size) { return i < 2 ? (format(o, size, "W%dAW 12:34 UTC", i + 1), 0) : -1; }
static int io_users(int i, char *o, int size) { return -1; }
static void io_talk(const char *l) { talked++; format(talk, sizeof talk, "%s", l); }
static const struct bbs_io io = { io_ask, io_done, io_mem, io_gone, io_seed, io_heard, io_users, io_talk };

static char all[65536];
static int n_all;

/* what goes on by itself until it wants a line or is over: all said */
static void settle(void)
{
    char t[BBS_CMD_ROOM];

    for (int k = 0; k < 400; k++) {
        int n = bbs_cmd_poll(&c, t, sizeof t);

        CHECK(n >= 0 && n <= (int)sizeof t);
        if (n_all + n < (int)sizeof all) {
            memcpy(all + n_all, t, (size_t)n);
            n_all += n;
        }
        if (!n && !bbs_cmd_busy(&c))
            break;
    }
    all[n_all] = 0;
}

static const char *say_(const char *line)
{
    char t[BBS_CMD_ROOM];

    n_all = bbs_cmd_input(&c, line, (int)strlen(line), t, sizeof t);
    memcpy(all, t, (size_t)n_all);
    settle();
    return all;
}

static void call_in(const char *who)
{
    fresh(who);
    bbs_cmd_io(&c, &io, 60);
}

static void hang_up(void)
{
    bbs_cmd_end(&c);
    for (int k = 0; k < 400 && !bbs_cmd_over(&c); k++) {
        char t[BBS_CMD_ROOM];

        bbs_cmd_poll(&c, t, sizeof t);
    }
    CHECK(bbs_cmd_over(&c));
    CHECK_EQ(mem_n, 0);                 /* all given back */
}

static int widest(const char *s)
{
    int w = 0, n = 0;

    for (; *s; s++) {
        n = *s == '\r' ? 0 : n + 1;
        if (n > w)
            w = n;
    }
    return w;
}

static void others(void)
{
    static char big[9000];

    sd_clear();
    call_in("K1ABC-7");
    say_("W\r");
    CHECK(has(all, "No files"));
    sd_put("NET.TXT", "Net at 7\r\non 145.01\n", 20);
    sd_put("MSG00001.TXT", "From: x\n", 8);
    sd_put("MSGS.TXT", "ok", 2);
    say_("W\r");
    CHECK(has(all, " 1 NET.TXT") && has(all, " 2 MSGS.TXT") && !has(all, "MSG0"));   /* the mail's files never */
    say_("D 1\r");
    CHECK(has(all, "Net at 7\ron 145.01\r") && has(all, "N0CALL-1>\r"));
    say_("D msgs.txt\r");
    CHECK(has(all, "ok\r"));
    say_("D MSG00001.TXT\r");
    CHECK(has(all, "W lists them") && !has(all, "From"));
    say_("I\r");
    CHECK(has(all, "the station of N0CALL"));
    sd_put("INFO.TXT", "QTH here\r\n", 10);
    say_("I\r");
    CHECK(has(all, "QTH here\r"));
    memset(big, 'x', sizeof big);
    sd_put("BIG.TXT", big, sizeof big);
    say_("D BIG.TXT\r");
    CHECK(n_all > (int)sizeof big);     /* in pieces, whole */
    say_("J\r");
    CHECK(has(all, "W1AW 12:34") && has(all, "W2AW"));
    say_("U\r");
    CHECK(has(all, "Nobody"));
    say_("T\r");
    say_("Hello op\r");
    CHECK_STR(talk, "Hello op");
    say_("/q\r");
    CHECK(has(all, "N0CALL-1>") && talked == 1);
    /* gone in the middle of a card job: the buffer is not given back early */
    n_all = bbs_cmd_input(&c, "D 1\r", 4, all, sizeof all);
    bbs_cmd_poll(&c, all, BBS_CMD_ROOM);
    hang_up();
    card_off = 1;
    call_in("K1ABC");
    say_("G\r");
    CHECK(has(all, "GUESS"));           /* no card: the short games */
    card_off = 0;
    hang_up();
}

static void short_games(void)
{
    int lo = 1, hi = 100, won = 0, lost = 0, drawn = 0;
    char t[8];

    sd_clear();
    call_in("K1ABC");
    say_("G\r");
    CHECK(has(all, "1 GUESS") && has(all, "4 LANDER"));
    say_("G 5\r");
    CHECK(has(all, "No such game"));
    say_("G chess\r");
    CHECK(has(all, "No such game"));
    say_("G guess\r");
    CHECK(has(all, "Your guess?"));
    for (int k = 0; k < 8; k++) {
        format(t, sizeof t, "%d\r", (lo + hi) / 2);
        say_(t);
        if (has(all, "Yes!"))
            break;
        if (has(all, "Higher"))
            lo = (lo + hi) / 2 + 1;
        else
            hi = (lo + hi) / 2 - 1;
    }
    CHECK(has(all, "Yes!") && has(all, "N0CALL-1>"));
    CHECK_EQ(c.state, BBS_CMD_READY);
    for (seed = 1; seed < 40; seed++) {
        say_("G HANGMAN\r");
        for (int k = 0; k < 26 && c.state == BBS_CMD_GAME; k++) {
            format(t, sizeof t, "%c\r", "ETAOINSHRDLCUMWFGYPBVKJXQZ"[k]);
            say_(t);
        }
        won += has(all, "Well done");
        lost += has(all, "Out of misses");
        CHECK_EQ(c.state, BBS_CMD_READY);
    }
    CHECK_EQ(won + lost, 39);
    CHECK(won && lost);
    won = 0;
    for (int first = 1; first <= 9; first++) {  /* squares from @first on: always an end, never two moves in one */
        say_("G TICTAC\r");
        for (int k = 0; k < 9 && c.state == BBS_CMD_GAME; k++) {
            format(t, sizeof t, "%d\r", (first + k - 1) % 9 + 1);
            say_(t);
        }
        CHECK_EQ(c.state, BBS_CMD_READY);
        won += has(all, "You win");
        drawn += has(all, "A draw") || has(all, "I win");
    }
    CHECK_EQ(won + drawn, 9);
    say_("G LANDER\r");
    for (int k = 0; k < 60 && c.state == BBS_CMD_GAME; k++) {   /* slow to 3 m/s and hold it */
        format(t, sizeof t, "%d\r", c.game.b > 3 ? 4 : 2);
        say_(t);
    }
    CHECK(has(all, "crater") || has(all, "Eagle"));
    say_("G LANDER\r");
    for (int k = 0; k < 60 && c.state == BBS_CMD_GAME; k++)
        say_("0\r");
    CHECK(has(all, "crater"));
    say_("G 4\r");
    say_("/NEW\r");
    CHECK(has(all, "Height 100"));
    say_("/Q\r");
    CHECK_EQ(c.state, BBS_CMD_READY);
    hang_up();
}

static uint8_t story[3][ZM_SIZE_MAX];
static int story_n[3];

static void zork_card(void)
{
    static const char *const name[] = { "ZORK1.Z3", "ZORK2.Z3", "ZORK3.Z3" };

    sd_clear();
    for (int i = 0; i < 3; i++) {
        char path[64];
        FILE *f;

        format(path, sizeof path, "../../../card/BBS/%s", name[i]);
        f = fopen(path, "rb");
        CHECK(f != 0);
        if (!f)
            continue;
        story_n[i] = (int)fread(story[i], 1, sizeof story[i], f);
        fclose(f);
        sd_put(name[i], story[i], story_n[i]);
    }
}

static void zork(void)
{
    static const char *const first[] = { "West of House", "Inside the Barrow", "Endless Stair" };
    char t[24];

    zork_card();
    for (int i = 0; i < 3; i++) {
        call_in("K1ABC-7");
        format(t, sizeof t, "G %d\r", i + 1);
        say_(t);
        CHECK(has(all, first[i]));
        CHECK(widest(all) <= 60);
        CHECK(c.game.z && c.game.z->sum_ok);
        say_("score\r");
        CHECK(has(all, "Your "));
        hang_up();
        call_in("K1ABC-7");             /* a dropped connection: it goes on */
        say_(t);
        CHECK(has(all, "goes on where you left it"));
        hang_up();
    }
    zork_card();                        /* no games kept */
    call_in("K1ABC-7");
    say_("G zork1\r");
    say_("open mailbox\r");
    CHECK(has(all, "reveals a leaflet"));
    say_("Read Leaflet\r");             /* capitals taken */
    CHECK(has(all, "WELCOME TO ZORK!"));
    say_("save\r");
    CHECK(has(all, "Ok"));
    CHECK_EQ(n_sd, 4);
    say_("drop leaflet\r");
    say_("i\r");
    CHECK(has(all, "empty-handed"));
    say_("restore\r");
    CHECK(has(all, "Ok"));
    say_("i\r");
    CHECK(has(all, "leaflet"));
    say_("n\r");
    CHECK(has(all, "North of House"));
    say_("/q\r");
    CHECK(has(all, "Your game is kept") && has(all, "N0CALL-1>"));
    CHECK_EQ(c.state, BBS_CMD_READY);
    CHECK_EQ(n_sd, 5);
    say_("G 1\r");
    say_("look\r");
    CHECK(has(all, "North of House"));
    say_("restart\r");
    say_("y\r");
    CHECK(has(all, "West of House"));
    say_("/new\r");
    CHECK(has(all, "West of House"));
    say_("quit\r");
    say_("y\r");
    CHECK_EQ(c.state, BBS_CMD_READY);
    CHECK_EQ(n_sd, 4);                  /* ended: nothing to go on with; the SAVE stays */
    hang_up();
    /* another caller has a game of their own */
    call_in("W1AW");
    say_("G 1\r");
    CHECK(has(all, "West of House"));
    say_("restore\r");
    CHECK(has(all, "Failed"));
    hang_up();                          /* a line played: kept */
    CHECK(n_sd == 5);
    /* a look and no line: what was kept is not lost */
    call_in("W1AW");
    say_("G 1\r");
    say_("n\r");
    hang_up();
    call_in("W1AW");
    bbs_cmd_input(&c, "G 1\r", 4, all, sizeof all);
    hang_up();                          /* gone while the card reads */
    call_in("W1AW");
    say_("G 1\r");
    say_("look\r");
    CHECK(has(all, "North of House"));
    card_off = 1;                       /* the card pulled: SAVE says so, the game goes on */
    say_("save\r");
    CHECK(has(all, "Failed"));
    say_("/q\r");
    CHECK(has(all, "could not be kept"));
    card_off = 0;
    hang_up();
    /* no memory, at each of the pieces */
    for (int k = 1; k <= 4; k++) {
        call_in("W1AW");
        mem_fail = k;
        say_("G 1\r");
        CHECK(has(all, "No room for it") || has(all, "No memory"));
        mem_fail = 0;
        hang_up();
    }
}

/* a walk far into Zork I: the ones who made the player wrong would not
 * come this far */
static void walk(void)
{
    static const char *const go[] = { "n", "e", "open window", "w", "w", "take lamp", "take sword", "move rug",
                                      "open trap door", "turn on lamp", "d", "n" };

    zork_card();
    seed = 5;
    call_in("K1ABC");
    say_("G 1\r");
    for (int i = 0; i < (int)(sizeof go / sizeof go[0]); i++) {
        char t[32];

        format(t, sizeof t, "%s\r", go[i]);
        say_(t);
    }
    CHECK(has(all, "The Troll Room") && has(all, "bloody axe"));
    for (int k = 0; k < 40 && c.state == BBS_CMD_GAME; k++) {   /* he or we */
        say_("kill troll with sword\r");
        if (has(all, "black fog") || has(all, "You have died"))
            break;
    }
    CHECK(has(all, "black fog") || has(all, "You have died"));
    hang_up();
}

/* nothing a file holds may do more than stop the game */
static void damaged(void)
{
    static struct zmach z;
    static uint8_t orig[ZM_DYN_MAX], *kept, *m;
    int n, stops = 0;
    uint32_t r = 12345;

    zork_card();
    m = malloc((size_t)story_n[0]);     /* exactly: the sanitizer sees a read past it */
    kept = malloc(ZM_STATE_MAX(ZM_DYN_MAX));
    for (int k = 0; k < 400; k++) {
        memcpy(m, story[0], (size_t)story_n[0]);
        for (int j = 0; j < 1 + k % 20; j++) {
            r ^= r << 13, r ^= r >> 17, r ^= r << 5;
            m[(r >> 3) % (k < 100 ? 64u : k < 250 ? 20000u : (unsigned)story_n[0])] = (uint8_t)(r >> 24);
        }
        if (!zm_dyn_size(m, (uint32_t)story_n[0]) || zm_open(&z, m, (uint32_t)story_n[0], orig, 9))
            continue;
        for (int l = 0; l < 12; l++) {
            for (int j = 0; j < 20 && zm_run(&z, 2000) == ZM_RUN; j++)
                z.out_n = 0;
            z.out_n = 0;
            if (z.state == ZM_SAVE || z.state == ZM_RESTORE)
                zm_result(&z, 0);
            else if (z.state == ZM_READ)
                zm_line(&z, l & 1 ? "take all, \"then\" go north" : "open mailbox");
            else if (z.state != ZM_RUN)
                break;
        }
        stops += z.state == ZM_ERROR;
        CHECK(z.state <= ZM_ERROR);
    }
    CHECK(stops > 20);
    /* a game kept, then cut short or changed: not taken, nothing changed */
    memcpy(m, story[0], (size_t)story_n[0]);
    CHECK_EQ(zm_open(&z, m, (uint32_t)story_n[0], orig, 9), 0);
    while (zm_run(&z, 1000) == ZM_RUN)
        z.out_n = 0;
    n = zm_state_put(&z, kept, ZM_STATE_MAX(ZM_DYN_MAX));
    CHECK(n > 40);
    CHECK_EQ(zm_state_get(&z, kept, (uint32_t)n), 0);
    for (int k = 0; k < n; k++) {
        uint8_t *cut = malloc((size_t)n);

        memcpy(cut, kept, (size_t)n);
        CHECK(zm_state_get(&z, cut, (uint32_t)k) != 0);
        cut[k] ^= 0x21;
        CHECK(zm_state_get(&z, cut, (uint32_t)n) != 0);
        if (k < n - 4) {                /* its checksum made right: still nothing out of bounds */
            uint32_t v = crc(cut, (uint32_t)n - 4);

            for (int j = 0; j < 4; j++)
                cut[n - 4 + j] = (uint8_t)(v >> (24 - 8 * j));
            if (!zm_state_get(&z, cut, (uint32_t)n)) {
                zm_result(&z, 1);
                if (z.state == ZM_READ)
                    zm_line(&z, "look");
                zm_run(&z, 3000);
                z.out_n = 0;
            }
        }
        free(cut);
    }
    CHECK_EQ(zm_state_put(&z, kept, 100) < 0, 1);       /* no room: said */
    free(m);
    free(kept);
}

int main(void)
{
    welcome();
    list_read();
    send();
    kill();
    bye_help();
    more_mail();
    others();
    short_games();
    zork();
    walk();
    damaged();
    sd_clear();
    return check_done("test_bbs_cmd");
}

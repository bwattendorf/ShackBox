/* bbs_cmd: the BBS's commands over a packet link (app/bbs_cmd.c) on the
 * mailbox (bbs_msg.c's, as the store bbs.c gives): the welcome, L(ist),
 * R(ead) n, S(end) call with a subject and body ended by /EX, K(ill) n,
 * B(ye), H(elp); what a caller may see and kill (their own mail, mail
 * they sent, ALL; the owner everything); lines split across frames,
 * CR, LF or CR LF; long lines and bodies cut; the box full. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../app/bbs_msg.c"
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

int main(void)
{
    welcome();
    list_read();
    send();
    kill();
    bye_help();
    return check_done("test_bbs_cmd");
}

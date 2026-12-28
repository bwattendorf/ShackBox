/* bbs_msg.c: message file names, the file's text both ways, the mailbox in
 * RAM; bbs_card.c on a FAT16 card image in RAM (as test_mpad.c): files
 * written, read back, deleted, bad ones skipped, only \IC-705\BBS touched;
 * with \SHACKBOX\BBS made: new mail there, an old message rewritten where
 * it is, both folders read (a number in both once, the new one's),
 * deleted from both */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "../fs/fat.c"
#include "fat_fail.h"
#include "../fs/sd_paths.c"
#include "../app/bbs_msg.c"
#include "../app/bbs_game.h"
#include "../app/bbs_card.c"
#include "../app/pkt_cfg.c"

extern uint32_t ic705_dir;              /* host.c's (remote/card.c's on the radio) */

static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));
static uint8_t buf[BBS_FILE_MAX] __attribute__((aligned(4)));
static char text[BBS_FILE_MAX];
static sbx_bbs_msg m, got, tmp;
static struct bbs_box box;

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f bbs.img; mkfs.vfat -C -F 16 bbs.img 16384 >/dev/null") ||
        !(fp = fopen("bbs.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK(v.spc * 512 <= sizeof zeros);
    CHECK_EQ(fat_write(0, "IC-705", zeros, 512 * v.spc, 0x5B87, 0), 0);
    for (uint32_t i = 0; i < v.root_sectors * 512; i += 32) {
        uint8_t *e = image + v.root_lba * 512 + i;

        if (!memcmp(e, "IC-705     ", 11)) {
            e[11] = 0x10;
            e[28] = e[29] = e[30] = e[31] = 0;
        }
    }
    cache_valid = 0;
    CHECK_EQ(fat_find_in(0, "IC-705", 1, &cluster, &size), 0);
    ic705_dir = cluster;
}

static void set(sbx_bbs_msg *x, const char *from, const char *to, const char *subj, const char *body)
{
    memset(x, 0, sizeof *x);
    memcpy(x->from, from, strlen(from) + 1);
    memcpy(x->to, to, strlen(to) + 1);
    memcpy(x->subject, subj, strlen(subj) + 1);
    memcpy(x->body, body, strlen(body) + 1);
}

static void test_names(void)
{
    char n[BBS_NAME_LEN];

    CHECK_EQ(bbs_msg_name(42, n), 0);
    CHECK_STR(n, "MSG00042.TXT");
    CHECK_EQ(bbs_msg_name(65535, n), 0);
    CHECK_STR(n, "MSG65535.TXT");
    CHECK_EQ(bbs_msg_name(0, n), -1);
    CHECK_EQ(bbs_msg_number("MSG00042.TXT"), 42);
    CHECK_EQ(bbs_msg_number("msg00042.txt"), 42);
    CHECK_EQ(bbs_msg_number("MSG65535.TXT"), 65535);
    CHECK_EQ(bbs_msg_number("MSG65536.TXT"), -1);
    CHECK_EQ(bbs_msg_number("MSG00000.TXT"), -1);
    CHECK_EQ(bbs_msg_number("MSG0004.TXT"), -1);
    CHECK_EQ(bbs_msg_number("MSG0004X.TXT"), -1);
    CHECK_EQ(bbs_msg_number("MSG00042.TX"), -1);
    CHECK_EQ(bbs_msg_number("MSG00042.TXTX"), -1);
    CHECK_EQ(bbs_msg_number("MPAD.CSV"), -1);
    CHECK_EQ(bbs_msg_number(""), -1);
    CHECK_EQ(bbs_msg_number(0), -1);
}

static void test_format(void)
{
    int n;

    set(&m, "W1AW", "N0CALL", "Meeting tonight", "Line one\rLine two\r");
    m.number = 42;
    n = bbs_msg_format(text, sizeof text, &m);
    CHECK(n > 0);
    CHECK_STR(text, "# Open705 BBS message (MENU > DIGITAL > BBS)\r\n"
                    "Number: 42\r\nFrom: W1AW\r\nTo: N0CALL\r\nSubject: Meeting tonight\r\nRead: 0\r\n"
                    "\r\nLine one\r\nLine two\r\n");
    CHECK_EQ(n, (int)strlen(text));
    CHECK_EQ(bbs_msg_parse(text, n, &got), 0);
    got.number = 42;                    /* the name's, not read from the text */
    CHECK(!memcmp(&got, &m, sizeof m));
    /* read: 1 both ways */
    m.read = 1;
    n = bbs_msg_format(text, sizeof text, &m);
    CHECK_EQ(bbs_msg_parse(text, n, &got), 0);
    CHECK_EQ(got.read, 1);
    /* too small: -1 and nothing half written */
    CHECK_EQ(bbs_msg_format(text, 60, &m), -1);
    CHECK_EQ(text[0], 0);
    CHECK_EQ(bbs_msg_format(text, n, &m), -1);         /* one short of the NUL */
    CHECK_EQ(bbs_msg_format(text, n + 1, &m), n);
    /* a field with a line end in it cannot break the header */
    set(&m, "W1\r\nTo: X", "N0CALL", "a\nRead: 1", "");
    m.number = 7;
    n = bbs_msg_format(text, sizeof text, &m);
    CHECK_EQ(bbs_msg_parse(text, n, &got), 0);
    CHECK_STR(got.from, "W1To: X");
    CHECK_STR(got.to, "N0CALL");
    CHECK_STR(got.subject, "aRead: 1");
    CHECK_EQ(got.read, 0);
    /* the longest body, every line empty: CR LF each, fits BBS_FILE_MAX */
    memset(&m, 0, sizeof m);
    memcpy(m.from, "W1AW-15", 8);
    memcpy(m.to, "N0CALL", 7);
    memset(m.subject, 'S', sizeof m.subject - 1);
    memset(m.body, '\r', sizeof m.body - 1);
    m.number = 65535;
    n = bbs_msg_format(text, sizeof text, &m);
    CHECK(n > 0 && n < BBS_FILE_MAX);
    CHECK_EQ(bbs_msg_parse(text, n, &got), 0);
    CHECK_EQ(strlen(got.body), 512u);
    CHECK_EQ(strlen(got.subject), 40u);
}

static void test_parse(void)
{
    static char big[1400];
    const char *t;
    int k;

    /* LF only, keys' case, spaces, comments, unknown keys, a line not Key: */
    t = "# hand written\nFROM :  W1AW  \nto:n0call\nX-Note: hi\nnot a field\nsubject: Hi\tthere\nREAD: 1\n\nBody\nTwo\n";
    CHECK_EQ(bbs_msg_parse(t, (int)strlen(t), &got), 0);
    CHECK_STR(got.from, "W1AW");
    CHECK_STR(got.to, "n0call");
    CHECK_STR(got.subject, "Hi there");
    CHECK_EQ(got.read, 1);
    CHECK_STR(got.body, "Body\rTwo\r");
    CHECK_EQ(got.number, 0);
    /* CR only; control bytes and 8-bit bytes dropped; a tab a space */
    t = "From: W1AW\rTo: N0CALL\r\rA\x01" "B\x80\tC\x7F\r";
    CHECK_EQ(bbs_msg_parse(t, (int)strlen(t), &got), 0);
    CHECK_STR(got.body, "AB C\r");
    CHECK_STR(got.subject, "");
    /* no body at all, but the empty line: fine */
    t = "From: W1AW\r\nTo: N0CALL\r\n\r\n";
    CHECK_EQ(bbs_msg_parse(t, (int)strlen(t), &got), 0);
    CHECK_STR(got.body, "");
    /* not messages */
    t = "From: W1AW\r\nTo: N0CALL\r\n";             /* no empty line */
    CHECK_EQ(bbs_msg_parse(t, (int)strlen(t), &got), -1);
    t = "From: W1AW\r\n\r\nbody";                    /* no To */
    CHECK_EQ(bbs_msg_parse(t, (int)strlen(t), &got), -1);
    t = "From: \r\nTo: N0CALL\r\n\r\nbody";          /* From empty */
    CHECK_EQ(bbs_msg_parse(t, (int)strlen(t), &got), -1);
    t = "From: \x01\x02\r\nTo: N0CALL\r\n\r\nbody";  /* From nothing once cleaned */
    CHECK_EQ(bbs_msg_parse(t, (int)strlen(t), &got), -1);
    CHECK_EQ(bbs_msg_parse("", 0, &got), -1);
    CHECK_EQ(bbs_msg_parse(0, 5, &got), -1);
    CHECK_EQ(bbs_msg_parse("\r\n", 2, &got), -1);
    /* a NUL inside: the length rules, the NUL dropped */
    CHECK_EQ(bbs_msg_parse("From: A\nTo: B\n\nx\0y", 18, &got), 0);
    CHECK_STR(got.body, "xy");
    /* the length is kept to: nothing past @n read */
    t = "From: W1AW\nTo: N0CALL\n\nabcdef";
    CHECK_EQ(bbs_msg_parse(t, (int)strlen(t) - 3, &got), 0);
    CHECK_STR(got.body, "abc");
    /* long values and a long body are cut to their fields */
    k = format(big, sizeof big, "From: ABCDEFGHIJKLMNOP\nTo: QRSTUVWXYZ0123\nSubject: ");
    for (int i = 0; i < 60; i++)
        big[k++] = 'x';
    big[k++] = '\n';
    big[k++] = '\n';
    for (int i = 0; i < 1000; i++)
        big[k++] = (char)('a' + i % 26);
    CHECK_EQ(bbs_msg_parse(big, k, &got), 0);
    CHECK_STR(got.from, "ABCDEFGHI");
    CHECK_STR(got.to, "QRSTUVWXY");
    CHECK_EQ(strlen(got.subject), 40u);
    CHECK_EQ(strlen(got.body), 512u);
    CHECK_EQ(got.body[512], 0);
}

static void test_clean(void)
{
    char d[8];

    CHECK_EQ(bbs_clean(d, sizeof d, "a\rb\tc\x01", -1, 0), 4);
    CHECK_STR(d, "ab c");
    CHECK_EQ(bbs_clean(d, sizeof d, "a\rb", -1, 1), 3);
    CHECK_STR(d, "a\rb");
    CHECK_EQ(bbs_clean(d, sizeof d, "0123456789", -1, 0), 7);
    CHECK_STR(d, "0123456");
    CHECK_EQ(bbs_clean(d, sizeof d, "0123456789", 3, 0), 3);
    CHECK_STR(d, "012");
    CHECK_EQ(bbs_clean(d, 0, "x", -1, 0), 0);
}

static void test_box(void)
{
    sbx_bbs_msg out;
    uint16_t num;

    bbs_box_init(&box);
    set(&m, "W1AW", "N0CALL", "s", "b");
    CHECK_EQ(bbs_box_add(&box, &m), -1);                 /* the card not read yet */
    box.ready = 1;
    CHECK_EQ(bbs_box_add(&box, &m), 0);
    CHECK_EQ(m.number, 1);
    CHECK_EQ(bbs_box_add(&box, &m), 1);
    CHECK_EQ(m.number, 2);
    CHECK_EQ(bbs_box_take_write(&box, &out), 1);
    CHECK_EQ(out.number, 1);
    CHECK_EQ(bbs_box_take_write(&box, &out), 1);
    CHECK_EQ(out.number, 2);
    CHECK_EQ(bbs_box_take_write(&box, &out), 0);
    CHECK_EQ(bbs_box_set_read(&box, 0), 0);
    CHECK_EQ(box.msg[0].read, 1);
    CHECK_EQ(bbs_box_take_write(&box, &out), 1);         /* read: written again */
    CHECK_EQ(out.number, 1);
    CHECK_EQ(bbs_box_set_read(&box, 0), 0);
    CHECK_EQ(bbs_box_take_write(&box, &out), 0);         /* already read: no change */
    CHECK_EQ(bbs_box_set_read(&box, 5), -1);
    CHECK_EQ(bbs_box_set_read(&box, -1), -1);
    bbs_box_retry(&box, 2);
    CHECK_EQ(bbs_box_take_write(&box, &out), 1);
    CHECK_EQ(out.number, 2);
    bbs_box_retry(&box, 99);                             /* gone: nothing */
    CHECK_EQ(bbs_box_take_write(&box, &out), 0);
    CHECK_EQ(bbs_box_find(&box, 2), 1);
    CHECK_EQ(bbs_box_find(&box, 3), -1);
    CHECK_EQ(bbs_box_remove(&box, 0), 0);
    CHECK_EQ(box.n, 1);
    CHECK_EQ(box.msg[0].number, 2);
    CHECK_EQ(bbs_box_remove(&box, 1), -1);
    CHECK_EQ(bbs_box_remove(&box, -1), -1);
    CHECK_EQ(bbs_box_take_delete(&box, &num), 1);
    CHECK_EQ(num, 1);
    CHECK_EQ(bbs_box_take_delete(&box, &num), 0);
    /* the deletions' queue full: refused, nothing lost */
    bbs_box_init(&box);
    box.ready = 1;
    for (int i = 0; i < BBS_DELS + 2; i++)
        bbs_box_add(&box, &m);
    for (int i = 0; i < BBS_DELS; i++)
        CHECK_EQ(bbs_box_remove(&box, 0), 0);
    CHECK_EQ(bbs_box_remove(&box, 0), -1);
    CHECK_EQ(box.n, 2);
    CHECK_EQ(bbs_box_take_delete(&box, &num), 1);
    CHECK_EQ(bbs_box_remove(&box, 0), 0);
    /* from the card: in number order, the newest BBS_MSGS kept */
    bbs_box_init(&box);
    for (int i = 0; i < BBS_MSGS + 3; i++) {
        m.number = (uint16_t)(i % 2 ? 100 + i : 200 - i);   /* in no order */
        CHECK_EQ(bbs_box_put(&box, &m), 0);
    }
    CHECK_EQ(box.n, BBS_MSGS);
    CHECK_EQ(box.dropped, 3);
    for (int i = 1; i < box.n; i++)
        CHECK(box.msg[i - 1].number < box.msg[i].number);
    CHECK_EQ(box.msg[BBS_MSGS - 1].number, 200);
    CHECK_EQ(bbs_box_put(&box, &m), -1);                 /* the same number again */
    m.number = 0;
    CHECK_EQ(bbs_box_put(&box, &m), -1);
    CHECK_EQ(bbs_box_take_write(&box, &out), 0);         /* read from the card: nothing to write */
    CHECK_EQ(box.next, 201);
    box.ready = 1;
    CHECK_EQ(bbs_box_add(&box, &m), -1);                 /* full */
    /* the numbers used up */
    bbs_box_init(&box);
    m.number = 65535;
    bbs_box_put(&box, &m);
    box.ready = 1;
    CHECK_EQ(box.next, 0);
    CHECK_EQ(bbs_box_add(&box, &m), -1);
}

static void put_box(const sbx_bbs_msg *x, void *ctx)
{
    bbs_box_put(ctx, x);
}

static int file_count(uint32_t dir, int *other)
{
    uint32_t c, s;
    int n = 0;
    char name[BBS_NAME_LEN];

    for (int i = 1; i < 300; i++) {
        bbs_msg_name((uint16_t)i, name);
        n += !fat_find_in(dir, name, 0, &c, &s);
    }
    *other = !fat_find_in(ic705_dir, "MPAD.CSV", 0, &c, &s);
    return n;
}

static void test_card(void)
{
    uint32_t dir, size;
    int bad = -1, other;
    static const char junk[] = "not a message at all";
    static uint8_t keep[32] __attribute__((aligned(4))) = "7.074000,USB\r\n";

    make_card();
    CHECK_EQ(fat_write(ic705_dir, "MPAD.CSV", keep, 14, 0x5B87, 0), 0);  /* another file */
    bbs_box_init(&box);
    /* no folder yet: no mail, no error */
    CHECK_EQ(bbs_card_load(ic705_dir, buf, &tmp, put_box, &box, &bad), 0);
    CHECK_EQ(bad, 0);
    CHECK(fat_find_in(ic705_dir, BBS_DIR, 1, &dir, &size) != 0);  /* and nothing made */
    CHECK_EQ(bbs_card_delete(ic705_dir, 3), 0);
    CHECK_EQ(bbs_card_load(0, buf, &tmp, put_box, &box, &bad), E_NOCARD);
    /* three written, read back */
    for (int i = 1; i <= 3; i++) {
        set(&m, "W1AW", "N0CALL", i == 2 ? "Second" : "Other", "Hello\rWorld\r");
        m.number = (uint16_t)(i * 10);
        m.read = i == 3;
        CHECK_EQ(bbs_card_write(ic705_dir, &m, buf), 0);
    }
    CHECK_EQ(fat_find_in(ic705_dir, BBS_DIR, 1, &dir, &size), 0);
    CHECK_EQ(fat_find_in(dir, "MSG00020.TXT", 0, &size, &size), 0);
    /* a junk file, a file of another name, a file too big: */
    memcpy(buf, junk, sizeof junk);
    CHECK_EQ(fat_write(dir, "MSG00005.TXT", buf, sizeof junk - 1, 0x5B87, 0), 0);
    CHECK_EQ(fat_write(dir, "NOTES.TXT", buf, sizeof junk - 1, 0x5B87, 0), 0);
    {
        static uint8_t huge[BBS_FILE_MAX + 512] __attribute__((aligned(4)));

        memset(huge, 'x', sizeof huge);
        CHECK_EQ(fat_write(dir, "MSG00006.TXT", huge, sizeof huge, 0x5B87, 0), 0);
    }
    bbs_box_init(&box);
    CHECK_EQ(bbs_card_load(ic705_dir, buf, &tmp, put_box, &box, &bad), 3);
    CHECK_EQ(bad, 2);
    CHECK_EQ(box.n, 3);
    CHECK_EQ(box.msg[0].number, 10);
    CHECK_EQ(box.msg[1].number, 20);
    CHECK_STR(box.msg[1].subject, "Second");
    CHECK_STR(box.msg[1].body, "Hello\rWorld\r");
    CHECK_EQ(box.msg[1].read, 0);
    CHECK_EQ(box.msg[2].read, 1);
    CHECK_EQ(box.next, 31);
    /* written again (read now): replaced, not doubled; then deleted;
     * each with a card error as the old clusters are given back, which
     * is done all the same (not tried again and again by bbs.c) */
    box.msg[1].read = 1;
    CHECK(fail_freeing(dir, "MSG00020.TXT"));
    CHECK_EQ(bbs_card_write(ic705_dir, &box.msg[1], buf), 0);
    CHECK(host_card_failed());
    CHECK(fail_freeing(dir, "MSG00010.TXT"));
    CHECK_EQ(bbs_card_delete(ic705_dir, 10), 0);
    CHECK(host_card_failed());
    host_card_fail_after(0, 0);
    CHECK_EQ(bbs_card_delete(ic705_dir, 10), 0);         /* gone already: fine */
    bbs_box_init(&box);
    CHECK_EQ(bbs_card_load(ic705_dir, buf, &tmp, put_box, &box, &bad), 2);
    CHECK_EQ(box.n, 2);
    CHECK_EQ(box.msg[0].number, 20);
    CHECK_EQ(box.msg[0].read, 1);
    /* more files than kept: the newest */
    fat_delete(dir, "MSG00005.TXT");
    fat_delete(dir, "MSG00006.TXT");
    for (int i = 100; i < 100 + BBS_MSGS + 4; i++) {
        set(&m, "W1AW", "N0CALL", "many", "");
        m.number = (uint16_t)i;
        CHECK_EQ(bbs_card_write(ic705_dir, &m, buf), 0);
    }
    bbs_box_init(&box);
    CHECK_EQ(bbs_card_load(ic705_dir, buf, &tmp, put_box, &box, &bad), BBS_MSGS + 6);
    CHECK_EQ(bad, 0);
    CHECK_EQ(box.n, BBS_MSGS);
    CHECK_EQ(box.dropped, 6);
    CHECK_EQ(box.msg[0].number, 104);    /* 20, 30, 100..103 not kept */
    CHECK_EQ(box.msg[BBS_MSGS - 1].number, 100 + BBS_MSGS + 3);
    CHECK_EQ(file_count(dir, &other), BBS_MSGS + 6);
    CHECK_EQ(other, 1);                                  /* MPAD.CSV left alone */
    /* the card's text is what a PC reads */
    CHECK_EQ(fat_find_in(dir, "MSG00020.TXT", 0, &dir, &size), 0);
    CHECK_EQ(fat_load(dir, size, buf, sizeof buf), 0);
    buf[size] = 0;
    CHECK_STR((const char *)buf, "# Open705 BBS message (MENU > DIGITAL > BBS)\r\nNumber: 20\r\nFrom: W1AW\r\n"
                                 "To: N0CALL\r\nSubject: Second\r\nRead: 1\r\n\r\nHello\r\nWorld\r\n");
}

static void test_folders(void)
{
    uint32_t old, nw, cl, size;
    int bad = -1, other;

    make_card();
    /* an older card: message 7 in \IC-705\BBS (no \SHACKBOX yet) */
    set(&m, "W1AW", "N0CALL", "Old", "Before\r");
    m.number = 7;
    CHECK_EQ(bbs_card_write(ic705_dir, &m, buf), 0);
    CHECK_EQ(fat_find_in(ic705_dir, BBS_DIR, 1, &old, &size), 0);
    CHECK_EQ(fat_find_in(old, "MSG00007.TXT", 0, &cl, &size), 0);
    /* the start makes \SHACKBOX\BBS: message 8 goes there */
    CHECK_EQ(sdp_start(), 0);
    CHECK_EQ(sdp_new_dir(SDP_BBS, &nw), 0);
    set(&m, "W1AW", "N0CALL", "New", "After\r");
    m.number = 8;
    CHECK_EQ(bbs_card_write(ic705_dir, &m, buf), 0);
    CHECK_EQ(fat_find_in(nw, "MSG00008.TXT", 0, &cl, &size), 0);
    CHECK_EQ(fat_find_in(old, "MSG00008.TXT", 0, &cl, &size), E_NOFILE);
    /* both read */
    bbs_box_init(&box);
    CHECK_EQ(bbs_card_load(ic705_dir, buf, &tmp, put_box, &box, &bad), 2);
    CHECK_EQ(bad, 0);
    CHECK_EQ(box.n, 2);
    CHECK_EQ(box.msg[0].number, 7);
    CHECK_EQ(box.msg[1].number, 8);
    /* 7 read: rewritten where it is, not doubled into the new folder */
    box.msg[0].read = 1;
    CHECK_EQ(bbs_card_write(ic705_dir, &box.msg[0], buf), 0);
    CHECK_EQ(fat_find_in(nw, "MSG00007.TXT", 0, &cl, &size), E_NOFILE);
    bbs_box_init(&box);
    CHECK_EQ(bbs_card_load(ic705_dir, buf, &tmp, put_box, &box, &bad), 2);
    CHECK_EQ(box.msg[0].read, 1);
    /* a twin of 8 in the old folder (copied there on a PC): read once,
     * the new folder's; deleted from both */
    CHECK_EQ(fat_find_in(nw, "MSG00008.TXT", 0, &cl, &size), 0);
    CHECK_EQ(fat_load(cl, size, buf, sizeof buf), 0);
    buf[size] = 0;
    {
        int found = 0;

        for (uint32_t i = 0; i + 12 <= size && !found; i++)
            if (!memcmp(buf + i, "Subject: New", 12)) {
                memcpy(buf + i + 9, "Twi", 3);
                found = 1;
            }
        CHECK(found);
    }
    CHECK_EQ(fat_write(old, "MSG00008.TXT", buf, size, 0x5B87, 0), 0);
    bbs_box_init(&box);
    CHECK_EQ(bbs_card_load(ic705_dir, buf, &tmp, put_box, &box, &bad), 2);
    CHECK_EQ(box.n, 2);
    CHECK_STR(box.msg[1].subject, "New");
    CHECK_EQ(bbs_card_delete(ic705_dir, 8), 0);
    CHECK_EQ(fat_find_in(nw, "MSG00008.TXT", 0, &cl, &size), E_NOFILE);
    CHECK_EQ(fat_find_in(old, "MSG00008.TXT", 0, &cl, &size), E_NOFILE);
    bbs_box_init(&box);
    CHECK_EQ(bbs_card_load(ic705_dir, buf, &tmp, put_box, &box, &bad), 1);
    CHECK_EQ(file_count(old, &other), 1);
    CHECK_EQ(file_count(nw, &other), 0);
}

/* the BBS's AUTO limits file (BBS\BBS.CFG, pkt_cfg.h): none at first;
 * written beside the mail and read back; damaged: the defaults; no card */
static void test_cfg_file(void)
{
    struct pkt_cfg c, d, def;
    uint8_t b[PKT_CFG_BYTES];
    int n;

    make_card();
    pkt_cfg_defaults(&def);
    CHECK(bbs_card_cfg_read(ic705_dir, buf, sizeof buf) < 0);          /* none yet */
    CHECK_EQ(bbs_card_cfg_read(0, buf, sizeof buf), E_NOCARD);
    pkt_cfg_defaults(&c);
    CHECK_EQ(pkt_cfg_set(&c, PKT_CFG_CONNS, 1), 0);
    CHECK_EQ(pkt_cfg_set(&c, PKT_CFG_REST_S, 600), 0);
    pkt_cfg_encode(&c, b);
    CHECK_EQ(bbs_card_cfg_write(ic705_dir, b, PKT_CFG_BYTES, buf), 0);
    n = bbs_card_cfg_read(ic705_dir, buf, sizeof buf);
    CHECK_EQ(n, PKT_CFG_BYTES);
    CHECK_EQ(pkt_cfg_decode(buf, n, &d), 0);
    CHECK(!memcmp(&c, &d, sizeof c));
    /* rewritten in place: the newer values */
    CHECK_EQ(pkt_cfg_set(&c, PKT_CFG_CONNS, 9), 0);
    pkt_cfg_encode(&c, b);
    CHECK_EQ(bbs_card_cfg_write(ic705_dir, b, PKT_CFG_BYTES, buf), 0);
    n = bbs_card_cfg_read(ic705_dir, buf, sizeof buf);
    CHECK_EQ(pkt_cfg_decode(buf, n, &d), 0);
    CHECK_EQ(d.v[PKT_CFG_CONNS], 9);
    /* damaged on the card: the defaults */
    b[8] ^= 1;
    CHECK_EQ(bbs_card_cfg_write(ic705_dir, b, PKT_CFG_BYTES, buf), 0);
    n = bbs_card_cfg_read(ic705_dir, buf, sizeof buf);
    CHECK_EQ(pkt_cfg_decode(buf, n, &d), -1);
    CHECK(!memcmp(&d, &def, sizeof d));
    CHECK_EQ(bbs_card_cfg_write(0, b, PKT_CFG_BYTES, buf), E_NOCARD);
    /* the mail beside it is not taken for a message, nor it for mail */
    bbs_box_init(&box);
    {
        int bad = -1;

        CHECK_EQ(bbs_card_load(ic705_dir, buf, &tmp, put_box, &box, &bad), 0);
        CHECK_EQ(bad, 0);
    }
}

/* the callers' files (bbs_card_files, get, put, drop): in the new folder
 * and the old; a kept game written over, cut short, deleted */
static void test_callers_files(void)
{
    static uint8_t a[1536] __attribute__((aligned(4))), b[1536] __attribute__((aligned(4)));
    struct bbs_file f[4];
    uint32_t bbs, shack, sbbs;

    make_card();
    CHECK_EQ(bbs_card_files(ic705_dir, "Z3", f, 4), 0);         /* no folder */
    CHECK(bbs_card_get(ic705_dir, "ZORK1.Z3", b, sizeof b) < 0);
    CHECK_EQ(bbs_card_drop(ic705_dir, "K1ABC.A00"), 0);
    CHECK_EQ(bbs_card_files(0, "Z3", f, 4), E_NOCARD);
    CHECK_EQ(fat_mkdir(ic705_dir, BBS_DIR, 0x5B87, 0, &bbs), 0);
    for (int i = 0; i < (int)sizeof a; i++)
        a[i] = (uint8_t)(i * 7);
    CHECK_EQ(fat_write(bbs, "ZORK2.Z3", a, 700, 0x5B87, 0), 0);
    CHECK_EQ(fat_write(bbs, "ZORK1.Z3", a, 600, 0x5B87, 0), 0);
    CHECK_EQ(fat_write(bbs, "NET.TXT", a, 10, 0x5B87, 0), 0);
    CHECK_EQ(bbs_card_files(ic705_dir, "Z3", f, 4), 2);         /* by name */
    CHECK_STR(f[0].name, "ZORK1.Z3");
    CHECK_EQ(f[0].size, 600);
    CHECK_STR(f[1].name, "ZORK2.Z3");
    CHECK_EQ(bbs_card_files(ic705_dir, "Z3", f, 1), 1);         /* room for one: the first */
    CHECK_STR(f[0].name, "ZORK1.Z3");
    CHECK_EQ(bbs_card_get(ic705_dir, "ZORK2.Z3", b, 1024), 700);
    CHECK(!memcmp(a, b, 700));
    CHECK_EQ(bbs_card_get(ic705_dir, "ZORK2.Z3", b, 512), E_TOOBIG);
    CHECK_EQ(bbs_card_put(ic705_dir, "K1ABC.A3F", a, 1500), 0);
    CHECK_EQ(bbs_card_get(ic705_dir, "K1ABC.A3F", b, sizeof b), 1500);
    CHECK_EQ(bbs_card_put(ic705_dir, "K1ABC.A3F", a + 4, 900), 0);      /* over the older */
    CHECK_EQ(bbs_card_get(ic705_dir, "K1ABC.A3F", b, sizeof b), 900);
    CHECK(!memcmp(a + 4, b, 900));
    CHECK_EQ(bbs_card_drop(ic705_dir, "K1ABC.A3F"), 0);
    CHECK_EQ(bbs_card_get(ic705_dir, "K1ABC.A3F", b, sizeof b), E_NOFILE);
    CHECK_EQ(bbs_card_drop(ic705_dir, "K1ABC.A3F"), 0);
    /* the games copied to \IC-705\BBS by setup are found beside \SHACKBOX\BBS */
    CHECK_EQ(fat_mkdir(0, "SHACKBOX", 0x5B87, 0, &shack), 0);
    CHECK_EQ(fat_mkdir(shack, BBS_DIR, 0x5B87, 0, &sbbs), 0);
    CHECK_EQ(fat_write(sbbs, "AMFV.Z3", a, 512, 0x5B87, 0), 0);
    CHECK_EQ(bbs_card_files(ic705_dir, "Z3", f, 4), 3);
    CHECK_STR(f[0].name, "AMFV.Z3");
    CHECK_EQ(bbs_card_get(ic705_dir, "ZORK1.Z3", b, 1024), 600);
}

int main(void)
{
    test_names();
    test_format();
    test_parse();
    test_clean();
    test_box();
    test_card();
    test_folders();
    test_cfg_file();
    test_callers_files();
    return check_done("test_bbs_msg");
}

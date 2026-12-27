/* The LOG SEND certificate store on a real FAT card image (app/cert_store.c,
 * app/cert_store_card.c, fs/fat_wipe.c, fs/fat.c): add, replace, remove, all
 * 8 places full, a power cut at every single write, the card pulled out. What
 * must hold: the old certificate or the new one whole at every step, a sealed
 * key and never an open one on the card, and nothing of a removed key left
 * anywhere on it. Made-up calls. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../fs/fat_wipe.c"
#include "../app/cert_store_card.c"

static uint8_t *image, *kept;
static long image_size;
static int writes, cut = -1;            /* the writes so far; from this one on none lands */
static int gone;                        /* the card is out */

int sd_read(uint32_t s, uint32_t n, void *b)
{
    if (gone || (uint64_t)(s + n) * 512 > (uint64_t)image_size)
        return E_CARD;
    memcpy(b, image + (size_t)s * 512, n * 512);
    return 0;
}

/* a cut is between sectors as well: a write of several is as many steps */
int sd_write(uint32_t s, uint32_t n, const void *b)
{
    if (gone || (uint64_t)(s + n) * 512 > (uint64_t)image_size)
        return E_CARD;
    for (uint32_t i = 0; i < n; i++) {
        if (cut >= 0 && writes >= cut) {
            gone = 1;                   /* the power: nothing more, not even a read */
            return E_CARD;
        }
        writes++;
        memcpy(image + (size_t)(s + i) * 512, (const uint8_t *)b + i * 512, 512);
    }
    return 0;
}

static struct cert_io io;
static struct cert_rec recs[CERT_SLOTS];
static int used[CERT_SLOTS];

/* the radio on again with this card */
static void power_on(void)
{
    gone = 0;
    cut = -1;
    dirty = cache_valid = 0;            /* fat.c begins anew */
    CHECK_EQ(fat_mount(), 0);
}

static int make_card(const char *type, int kb)
{
    char cmd[120];
    uint32_t dir;
    FILE *f;

    snprintf(cmd, sizeof cmd, "rm -f cert.img; mkfs.vfat -C %s cert.img %d >/dev/null", type, kb);
    if (system(cmd) || !(f = fopen("cert.img", "rb")))
        return 0;
    fseek(f, 0, SEEK_END);
    image_size = ftell(f);
    rewind(f);
    image = realloc(image, (size_t)image_size);
    kept = realloc(kept, (size_t)image_size);
    image_size = (long)fread(image, 1, (size_t)image_size, f);
    fclose(f);
    remove("cert.img");
    gone = 0;
    cut = -1;
    dirty = cache_valid = 0;
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, "IC-705", CS_DATE, 0, &dir), 0);      /* the stock firmware makes it */
    power_on();
    ic705_dir = dir;
    if (type[3] == '1')                 /* one card with ShackBox's own folders, one without */
        CHECK_EQ(sdp_start(), 0);
    cert_store_card_io(&io);
    return 1;
}

static int fsck(void)
{
    FILE *f = fopen("cert.img", "wb");
    int r;

    fwrite(image, 1, (size_t)image_size, f);
    fclose(f);
    r = system("fsck.fat -n cert.img >cert.out 2>&1 || { cat cert.out; exit 1; }");
    remove("cert.img");
    remove("cert.out");
    return r == 0;
}

/* a sealed key of its own kind: the magic, then words that name it */
#define KEY_LEN 1470
static uint8_t keyb[2048];
static uint32_t make_key(int kind)
{
    memcpy(keyb, "SBXK", 4);
    for (int i = 4; i < KEY_LEN; i += 8) {
        char t[12];

        format(t, sizeof t, "<%02d%04d>", kind, i);
        memcpy(keyb + i, t, KEY_LEN - i < 8 ? (unsigned)(KEY_LEN - i) : 8);
    }
    return KEY_LEN;
}

/* how many pieces of key @kind are anywhere on the card */
static int pieces(int kind)
{
    char t[8];
    int n = 0;

    format(t, sizeof t, "<%02d", kind);
    for (long i = 0; i + 8 <= image_size; i++)
        if (image[i] == '<' && image[i + 7] == '>' && !memcmp(image + i, t, 3))
            n++;
    return n;
}

/* and the certificate itself, as that key's */
#define DER_LEN 1210
static uint8_t derb[CERT_DER_MAX];
static uint32_t make_der(int kind)
{
    make_key(kind + 40);
    memcpy(derb, keyb, DER_LEN);
    derb[0] = 0x30;
    return DER_LEN;
}

/* slot @slot's Cn.DER is @kind's, whole, read into a place not aligned */
static int der_is_kind(int slot, int kind)
{
    static uint8_t room[CERT_DER_MAX + 8];
    uint32_t n = 0, want = make_der(kind);

    memset(room, 0x5a, sizeof room);
    return cert_store_read_der(&io, slot, room + 1, CERT_DER_MAX, &n) == CERT_IO_OK && n == want &&
           !memcmp(room + 1, derb, want) && room[0] == 0x5a && room[1 + want] == 0x5a;
}

/* slot @slot's Cn.SEA is key @kind, whole */
static int key_is_kind(int slot, int kind)
{
    static uint8_t b[2048] __attribute__((aligned(4)));
    uint32_t dir, cl, size, want = make_key(kind);
    char name[12];

    cs_name(name, slot, CERT_WHICH_SEA);
    return !cs_dir(0, &dir) && !fat_find_in(dir, name, 0, &cl, &size) && size == want &&
           !fat_load(cl, size, b, sizeof b) && !memcmp(b, keyb, want);
}

static struct cert_rec rec(const char *call, int year)
{
    struct cert_rec r;

    memset(&r, 0, sizeof r);
    strcpy((char *)r.f.call, call);
    r.f.dxcc = 291;
    r.f.valid_from = (struct cert_date){ (uint16_t)year, 1, 1 };
    r.f.valid_to = (struct cert_date){ (uint16_t)(year + 3), 1, 1 };
    strcpy(r.serial, "17E5B2");
    strcpy(r.profile, "Home");
    return r;
}

static int add(const char *call, int year, int kind)
{
    struct cert_rec r = rec(call, year);
    uint32_t d = make_der(kind), n = make_key(kind);

    return cert_store_add(&io, &r, derb, d, keyb, n);
}

static int list(void)
{
    int e = -1;

    return cert_store_list(&io, recs, used, &e);
}

static void in_and_out(void)
{
    int s, t;

    CHECK_EQ(list(), 0);                        /* no TQ8 folder yet */
    CHECK_EQ(cert_store_remove(&io, 3), 0);
    s = add("Q0AAA", 2026, 1);
    CHECK(s >= 0);
    CHECK_EQ(list(), 1);
    CHECK_STR((char *)recs[s].f.call, "Q0AAA");
    CHECK_STR(recs[s].profile, "Home");
    CHECK_EQ(recs[s].f.valid_to.y, 2029);
    CHECK(key_is_kind(s, 1));
    CHECK(der_is_kind(s, 1));

    /* replaced: the new one, and of the old key nothing anywhere */
    t = add("Q0AAA", 2028, 2);
    CHECK(t >= 0 && t != s);
    CHECK_EQ(list(), 1);
    CHECK_EQ(recs[t].f.valid_to.y, 2031);
    CHECK(key_is_kind(t, 2));
    CHECK(der_is_kind(t, 2));
    CHECK_EQ(pieces(1), 0);
    CHECK_EQ(pieces(41), 0);                    /* the ham's name and e-mail are in it */
    CHECK(pieces(2) > 100);

    /* removed: nothing anywhere */
    CHECK_EQ(cert_store_remove(&io, t), 0);
    CHECK_EQ(list(), 0);
    CHECK_EQ(pieces(2), 0);
    CHECK_EQ(pieces(42), 0);

    /* loaded by a build before Cn.DER: listed, and said to have none, not
     * the one a power cut left there of another */
    t = add("Q0AAA", 2026, 1);
    CHECK_EQ(cs_wipe(0, t, CERT_WHICH_CRT), 0);
    CHECK_EQ(cs_wipe(0, t, CERT_WHICH_SEA), 0);
    {
        struct cert_rec r = rec("Q0AAB", 2026);
        uint8_t b[600];
        uint32_t n = 7;

        CHECK_EQ(cert_store_add(&io, &r, 0, 0, keyb, make_key(3)), t);
        CHECK_EQ(list(), 1);
        CHECK_EQ(cert_store_read_der(&io, t, b, sizeof b, &n), CERT_IO_NONE);
        CHECK_EQ(cert_store_remove(&io, t), 0);
        t = add("Q0AAA", 2026, 1);
        CHECK_EQ(cert_store_read_der(&io, t, b, sizeof b, &n), CERT_IO_NONE);   /* no room for it */
        CHECK_EQ(cert_store_remove(&io, t), 0);
    }
    CHECK(fsck());
}

static void full(void)
{
    char call[8];
    int s = -1;

    for (int i = 0; i < CERT_SLOTS; i++) {
        format(call, sizeof call, "Q%dBBB", i);
        CHECK(add(call, 2026, 10 + i) >= 0);
    }
    CHECK_EQ(list(), CERT_SLOTS);
    for (int i = 0; i < CERT_SLOTS; i++)
        CHECK(der_is_kind(i, 10 + i));
    /* a ninth, and a replace: refused, and all eight as they were */
    memcpy(kept, image, (size_t)image_size);
    CHECK_EQ(add("Q9CCC", 2026, 30), CERT_ADD_FULL);
    CHECK_EQ(add("Q3BBB", 2027, 31), CERT_ADD_FULL);
    CHECK_EQ(memcmp(kept, image, (size_t)image_size), 0);
    /* one removed: then it goes */
    CHECK_EQ(cert_store_remove(&io, 5), 0);
    CHECK_EQ(pieces(15), 0);
    s = add("Q3BBB", 2027, 31);
    CHECK_EQ(s, 5);
    CHECK_EQ(list(), 7);
    CHECK_EQ(pieces(13), 0);
    for (int i = 0; i < CERT_SLOTS; i++)
        CHECK_EQ(cert_store_remove(&io, i), 0);
    CHECK_EQ(list(), 0);
    CHECK(fsck());
}

/* the power cut at every write of @what, the card as it was before each:
 * then the radio on again. @what 0: a first one added, 1: replaced, 2:
 * removed. */
static void cuts(int what)
{
    int total, old = -1, whole_old = 0, whole_new = 0, none = 0;

    if (what) {
        old = add("Q0AAA", 2026, 1);
        CHECK(old >= 0);
    }
    CHECK(add("Q7ZZZ", 2026, 7) >= 0);          /* another's: never touched */
    memcpy(kept, image, (size_t)image_size);
    writes = 0;
    CHECK(what == 2 ? cert_store_remove(&io, old) == 0 : add("Q0AAA", 2028, 2) >= 0);
    total = writes;
    CHECK(total > 6);

    for (int c = 0; c < total; c++) {
        int n, r, mine = 0, other = 0;

        memcpy(image, kept, (size_t)image_size);
        power_on();
        writes = 0;
        cut = c;
        r = what == 2 ? cert_store_remove(&io, old) : add("Q0AAA", 2028, 2);
        power_on();
        n = list();
        CHECK(n >= 0);
        /* it is said, but for a cut in giving back a wiped file's clusters:
         * by then it is done */
        if (r >= 0)                     /* (or the old one's key is there still, and that is said too) */
            CHECK_EQ(n, what == 2 ? 1 : r & CERT_ADD_OLD_KEPT && n == 3 ? 3 : 2);
        CHECK(cert_store_tidy(&io) >= 0);
        CHECK_EQ(list(), n);                    /* nothing listed is touched, */
        for (int s = 0; s < CERT_SLOTS; s++) {  /* and no rests are left (a cut add's key: written over by the next) */
            CHECK(io.state(io.ctx, s) != CERT_AT_RESTS);
            CHECK(!used[s] || io.state(io.ctx, s) == CERT_AT_KEY);
            CHECK(what != 2 || used[s] || io.state(io.ctx, s) == CERT_AT_EMPTY);
        }
        for (int s = 0; s < CERT_SLOTS; s++) {
            int kind;

            if (!used[s])
                continue;
            if (host_same((char *)recs[s].f.call, "Q7ZZZ")) {
                other++;
                CHECK(key_is_kind(s, 7));
                CHECK(der_is_kind(s, 7));
                continue;
            }
            /* every one listed is whole: its own fields with its own key */
            CHECK_STR((char *)recs[s].f.call, "Q0AAA");
            kind = recs[s].f.valid_to.y == 2029 ? 1 : 2;
            CHECK(key_is_kind(s, kind));
            CHECK(der_is_kind(s, kind));
            mine++;
            whole_old += kind == 1;
            whole_new += kind == 2;
        }
        CHECK_EQ(other, 1);
        if (what == 1)
            CHECK(mine >= 1);                   /* the old or the new: never neither */
        none += !mine;

        /* and going on from there comes to the whole one, with nothing of
         * the old key left on the card */
        if (what == 2) {
            CHECK_EQ(cert_store_remove(&io, old), 0);
            CHECK_EQ(list(), 1);
        } else {
            CHECK(add("Q0AAA", 2028, 2) >= 0);
            for (int s = 0, i = list(); i > 2 && s < CERT_SLOTS; s++)   /* the cut left two of them */
                if (used[s] && recs[s].f.valid_to.y == 2029)
                    CHECK_EQ(cert_store_remove(&io, s), 0);
        }
        if (what) {
            CHECK_EQ(pieces(1), 0);
            CHECK_EQ(pieces(41), 0);
        }
    }
    if (what == 1)
        CHECK(whole_old && whole_new && !none);
    if (what == 2)
        CHECK(whole_old && none);
}

/* the card pulled out: every call says so, nothing hangs, and the card is
 * as it was */
static void pulled(void)
{
    int s = add("Q0AAA", 2026, 1);

    CHECK(s >= 0);
    memcpy(kept, image, (size_t)image_size);
    gone = 1;
    CHECK_EQ(list(), -1);
    CHECK_EQ(add("Q0AAA", 2028, 2), CERT_ADD_IO);
    CHECK(cert_store_remove(&io, s) < 0);
    CHECK_EQ(memcmp(kept, image, (size_t)image_size), 0);
    power_on();
    CHECK_EQ(list(), 1);
    CHECK(key_is_kind(s, 1));
}

/* the wipe of any file (the .p12 at DONE): its own sectors, all of them */
static void wipe(void)
{
    static uint8_t big[20000] __attribute__((aligned(4)));
    uint32_t cl, size;

    for (int n = 1; n <= 20000; n = n * 5 + 311) {
        for (int i = 0; i < n; i++)
            big[i] = "P12P12.."[i % 8];
        CHECK_EQ(fat_done(fat_write(0, "MY.P12", big, (uint32_t)n, CS_DATE, 0)), 0);
        CHECK_EQ(fat_wipe(0, "MY.P12"), 0);
        CHECK_EQ(fat_find_in(0, "MY.P12", 0, &cl, &size), E_NOFILE);
        size = 0;
        for (long i = 0; i + 6 <= image_size; i++)
            size += !memcmp(image + i, "P12P12", 6);
        CHECK_EQ(size, 0);
    }
    CHECK_EQ(fat_wipe(0, "MY.P12"), E_NOFILE);
    CHECK_EQ(fat_done(fat_write(0, "EMPTY.P12", big, 0, CS_DATE, 0)), 0);
    CHECK_EQ(fat_wipe(0, "EMPTY.P12"), 0);
    CHECK(fsck());
}

/* files in the folder that are none of ours, or hurt: never listed, and
 * their places usable */
static void hurt(void)
{
    static uint8_t junk[3000] __attribute__((aligned(4)));
    uint32_t dir;
    int s;

    CHECK_EQ(cs_dir(1, &dir), 0);
    memset(junk, 'x', sizeof junk);
    CHECK_EQ(fat_done(fat_write(dir, "C0.CRT", junk, sizeof junk, CS_DATE, 0)), 0);     /* too long */
    CHECK_EQ(fat_done(fat_write(dir, "C0.SEA", junk, 100, CS_DATE, 0)), 0);
    s = add("Q0AAA", 2026, 1);
    CHECK(s >= 0);
    CHECK_EQ(list(), 1);
    CHECK(key_is_kind(s, 1));
    memset(junk, 0, sizeof junk);                       /* a key wiped, its fields still there */
    {
        char name[12];

        cs_name(name, s, CERT_WHICH_SEA);
        CHECK_EQ(fat_done(fat_write(dir, name, junk, KEY_LEN, CS_DATE, 0)), 0);
    }
    CHECK_EQ(list(), 0);
    CHECK(add("Q0AAA", 2026, 1) >= 0);
    CHECK_EQ(list(), 1);
}

int main(void)
{
    static const struct { const char *type; int kb; } card[2] = { { "-F 16", 16384 }, { "-F 32 -s 1", 40960 } };

    for (int i = 0; i < 2; i++) {
        void (*const part[])(void) = { in_and_out, full, pulled, wipe, hurt };

        for (unsigned p = 0; p < sizeof part / sizeof part[0]; p++) {
            if (!make_card(card[i].type, card[i].kb)) {
                CHECK(!"mkfs.vfat made an image");
                return check_done("test_cert_card");
            }
            part[p]();
        }
        for (int what = 0; what < 3; what++) {
            CHECK(make_card(card[i].type, card[i].kb));
            cuts(what);
        }
    }
    return check_done("test_cert_card");
}

/* wifi_roots.c with the Wi-Fi module's serial-flash file system stood in for
 * (a tiny in-RAM store below): the owner's opt-in gate (off = nothing written,
 * no CA file named), provisioning that writes each shipped root and reads it
 * back, that a second call writes nothing (idempotent), that a root already on
 * the module is left alone, a wrong-size / wrong-byte stored file is rewritten,
 * a write the module refuses is reported (and the root stays not-present),
 * a power loss mid-write leaves the old file (never a usable partial) and the
 * next call finishes the job, the host -> CA-file map, and that nothing here
 * ever disables the certificate store or names a CA file the module lacks.
 *
 * The module is a stand-in: its real behaviour (does a user CA DER verify on
 * this NWP, or must the TI catalog check be disabled; does it take an EC
 * P-384 root) is an on-radio question, see docs/cloud/b4-wifi-roots.md. */
#include "host.h"
#include <ti/drivers/net/wifi/simplelink.h>    /* also pulls <string.h> */
#include "launch.h"
static uint8_t kept[LAUNCH_KEPT_SIZE];
#define WIFI_ROOTS_KEPT kept
#include "../wifi/wifi_roots.c"

static uint8_t row;                     /* settings.h wifi_roots, byte 923 */
void settings_read(size_t off, void *dst, size_t n)
{
    CHECK_EQ(off, 923);
    CHECK_EQ(n, 1);
    *(uint8_t *)dst = row;
}

/* ----------------------------------------------------------- the module */

#define FS_MAX_FILES 8
#define FS_MAX_BYTES 2048

struct fsfile {
    char name[64];
    unsigned char data[FS_MAX_BYTES];
    int len;                    /* committed length; -1 = does not exist */
};
static struct fsfile fs[FS_MAX_FILES];

/* one open write session (fail-safe staging) */
static int w_open;              /* a create/write handle is open */
static int w_file;              /* index being written */
static unsigned char w_stage[FS_MAX_BYTES];
static int w_len;

/* scripted faults */
static int open_err;            /* sl_FsOpen returns this (<0) when set */
static int write_err;           /* sl_FsWrite returns this (<0) when set */
static int close_err;           /* sl_FsClose returns this (<0) when set */
static int power_loss;          /* close discards the staging (no commit) */
static int read_eof_err;        /* a read at/after EOF returns this (<0) when
                                 * set, instead of 0 (some real modules do) */
static const char *forgets;     /* a file with this name reads back one bit wrong */
static int short_write;         /* when >0, sl_FsWrite stages only this many
                                 * bytes and returns that count (a short write) */

/* counters */
static int opens_w, opens_r, writes, closes, reads;

static int fs_find(const char *name)
{
    for (int i = 0; i < FS_MAX_FILES; i++)
        if (fs[i].len >= 0 && !strcmp(fs[i].name, name))
            return i;
    return -1;
}

static int fs_slot(const char *name)
{
    int i = fs_find(name);
    if (i >= 0)
        return i;
    for (i = 0; i < FS_MAX_FILES; i++)
        if (fs[i].len < 0)
            return i;
    return -1;
}

_i32 sl_FsOpen(const _u8 *name, const _u32 flags, _u32 *tok)
{
    if (tok)
        *tok = 0;
    if (open_err)
        return open_err;
    if (flags & SL_FS_READ) {                   /* open for read */
        int i = fs_find((const char *)name);
        if (i < 0)
            return SL_ERROR_FS_FILE_NOT_EXISTS;
        opens_r++;
        return 100 + i;                         /* read handle */
    }
    /* a create/write session */
    int i = fs_slot((const char *)name);
    if (i < 0)
        return SL_ERROR_FS_FILE_TABLE_LOAD_FAILED;
    opens_w++;
    w_open = 1;
    w_file = i;
    w_len = 0;
    strcpy(fs[i].name, (const char *)name);
    return 1;                                   /* write handle */
}

_i32 sl_FsWrite(const _i32 h, _u32 off, _u8 *data, _u32 len)
{
    if (write_err)
        return write_err;
    if (h != 1 || !w_open)
        return -1;
    if (short_write && (int)len > short_write)   /* a partial write */
        len = (_u32)short_write;
    if (off + len > FS_MAX_BYTES)
        return -1;
    memcpy(w_stage + off, data, len);
    if ((int)(off + len) > w_len)
        w_len = (int)(off + len);
    writes++;
    return (_i32)len;
}

_i16 sl_FsClose(const _i32 h, const _u8 *cert, const _u8 *sig, const _u32 siglen)
{
    if (h >= 100) {                             /* a read handle */
        return 0;
    }
    if (!w_open)
        return -1;
    closes++;
    /* TI's abort convention: close with signature 'A', len 1 discards the
     * staged (fail-safe) file and keeps the old one. A successful close. */
    if (sig && siglen == 1 && sig[0] == 'A') {
        w_open = 0;
        return 0;
    }
    if (close_err || power_loss) {
        /* fail-safe: the staging is thrown away; the old file (if any)
         * stays as it was. Never a partial committed file. */
        w_open = 0;
        return close_err ? (_i16)close_err : (_i16)SL_ERROR_FS_FILE_HAS_NOT_BEEN_CLOSE_CORRECTLY;
    }
    memcpy(fs[w_file].data, w_stage, (unsigned)w_len);
    fs[w_file].len = w_len;
    w_open = 0;
    return 0;
}

_i32 sl_FsRead(const _i32 h, _u32 off, _u8 *data, _u32 len)
{
    int i = h - 100;
    if (i < 0 || i >= FS_MAX_FILES || fs[i].len < 0)
        return -1;
    reads++;
    if ((int)off >= fs[i].len)
        return read_eof_err ? read_eof_err : 0; /* EOF: 0, or a module error */
    int n = fs[i].len - (int)off;
    if (n > (int)len)
        n = (int)len;
    memcpy(data, fs[i].data + off, (unsigned)n);
    if (forgets && !strcmp(fs[i].name, forgets) && off == 0)
        data[1] ^= 1;
    return n;
}

static void module_reset(void)
{
    for (int i = 0; i < FS_MAX_FILES; i++)
        fs[i].len = -1;
    w_open = 0;
    open_err = write_err = close_err = power_loss = read_eof_err = 0;
    short_write = 0;
    forgets = 0;
    opens_w = opens_r = writes = closes = reads = 0;
}

/* a committed file already on the module, as if written before */
static void module_put(const char *name, const unsigned char *d, int n)
{
    int i = fs_slot(name);
    strcpy(fs[i].name, name);
    memcpy(fs[i].data, d, (unsigned)n);
    fs[i].len = n;
}

/* ----------------------------------------------------- a fake catalog */

/* not real certificates: three small DER-shaped blobs, enough to prove the
 * provisioning logic. The real roots are in wifi_roots_der.h (generated). */
static const unsigned char der_a[] = { 0x30, 0x03, 1, 2, 3 };
static const unsigned char der_b[] = { 0x30, 0x05, 9, 8, 7, 6, 5 };
static const unsigned char der_c[200] = { 0x30, 0x82, 0, 196, 0x11, 0x22 };

static const struct wifi_root fake_roots[] = {
    { "root_a.der", der_a, sizeof der_a },
    { "root_b.der", der_b, sizeof der_b },
    { "root_c.der", der_c, sizeof der_c },
};
static const struct wifi_root_host fake_hosts[] = {
    { "a.example", "root_a.der" },
    { "b.example", "root_b.der" },
    { "both.example", "root_a.der" },       /* primary root a */
    { "c.example", "root_c.der" },
};

static void use_fake(void)
{
    wifi_roots_use(fake_roots, 3, fake_hosts, 4);
}

/* ------------------------------------------------------------- the tests */

static void t_disabled(void)
{
    int w = 7;
    module_reset();
    use_fake();
    wifi_roots_set_enabled(0);
    CHECK_EQ(wifi_roots_enabled(), 0);
    CHECK_EQ(wifi_roots_provision(&w), WIFI_ROOTS_DISABLED);
    CHECK_EQ(w, 0);
    CHECK_EQ(opens_w, 0);               /* nothing written */
    CHECK_EQ(writes, 0);
    CHECK_EQ(closes, 0);
    CHECK_EQ(wifi_roots_count_present(), 0);
    /* and no CA file named while off, even for a known host */
    CHECK(wifi_roots_ca_for_host("a.example") == 0);
}

static void t_provision_fresh(void)
{
    int w = -1;
    module_reset();
    use_fake();
    wifi_roots_set_enabled(1);
    CHECK_EQ(wifi_roots_provision(&w), WIFI_ROOTS_OK);
    CHECK_EQ(w, 3);                     /* all three written */
    CHECK_EQ(wifi_roots_count_present(), 3);
    CHECK_EQ(opens_w, 3);
    CHECK_EQ(writes, 3);
    CHECK_EQ(closes, 3);
    /* the stored bytes equal the roots */
    int i = fs_find("root_c.der");
    CHECK(i >= 0 && fs[i].len == (int)sizeof der_c);
    CHECK(i >= 0 && !memcmp(fs[i].data, der_c, sizeof der_c));
    /* idempotent: a second call writes nothing */
    w = -1;
    CHECK_EQ(wifi_roots_provision(&w), WIFI_ROOTS_OK);
    CHECK_EQ(w, 0);
    CHECK_EQ(opens_w, 3);               /* unchanged */
    CHECK_EQ(writes, 3);
}

static void t_one_already_there(void)
{
    int w = -1;
    module_reset();
    use_fake();
    wifi_roots_set_enabled(1);
    module_put("root_b.der", der_b, sizeof der_b);  /* as if written before */
    CHECK_EQ(wifi_roots_provision(&w), WIFI_ROOTS_OK);
    CHECK_EQ(w, 2);                     /* a and c written, b left alone */
    CHECK_EQ(wifi_roots_present("root_b.der"), 1);
    CHECK_EQ(wifi_roots_count_present(), 3);
}

static void t_wrong_bytes_rewritten(void)
{
    int w = -1;
    unsigned char wrong[] = { 0x30, 0x05, 1, 1, 1, 1, 1 };  /* b's size, other bytes */
    module_reset();
    use_fake();
    wifi_roots_set_enabled(1);
    module_put("root_b.der", wrong, sizeof wrong);
    CHECK_EQ(wifi_roots_provision(&w), WIFI_ROOTS_OK);
    CHECK_EQ(w, 3);                     /* b rewritten too */
    int i = fs_find("root_b.der");
    CHECK(i >= 0 && !memcmp(fs[i].data, der_b, sizeof der_b));
}

static void t_wrong_size_rewritten(void)
{
    int w = -1;
    module_reset();
    use_fake();
    wifi_roots_set_enabled(1);
    /* a stored file that starts with root_c's bytes but is longer */
    unsigned char big[sizeof der_c + 10];
    memcpy(big, der_c, sizeof der_c);
    memset(big + sizeof der_c, 0, 10);
    module_put("root_c.der", big, sizeof big);
    CHECK_EQ(wifi_roots_provision(&w), WIFI_ROOTS_OK);
    int i = fs_find("root_c.der");
    CHECK(i >= 0 && fs[i].len == (int)sizeof der_c);   /* trimmed to the real size */
}

static void t_write_refused(void)
{
    int w = -1;
    module_reset();
    use_fake();
    wifi_roots_set_enabled(1);
    write_err = SL_ERROR_FS_CORRUPTED_ERR;
    CHECK_EQ(wifi_roots_provision(&w), WIFI_ROOTS_MODULE_ERR);
    CHECK_EQ(wifi_roots_count_present(), 0);     /* none marked present */
    /* a known host gets no CA file when its root is not present */
    CHECK(wifi_roots_ca_for_host("a.example") == 0);
}

static void t_short_write_keeps_old(void)
{
    /* M2: a write that short-writes (not an all-or-nothing error) must not
     * replace a previously-good copy with a truncated file. write_root must
     * abort the fail-safe file on a short write, not commit it. Here root_b
     * already holds an old copy (wrong bytes, so it is rewritten); the rewrite
     * short-writes. The old copy must stay and root_b must not be present. */
    int w = -1;
    unsigned char old_b[] = { 0x30, 0x05, 1, 1, 1, 1, 1 };  /* root_b's length */
    module_reset();
    use_fake();
    wifi_roots_set_enabled(1);
    module_put("root_b.der", old_b, sizeof old_b);  /* an old copy on the module */
    short_write = 2;                                /* every rewrite short-writes */
    CHECK_EQ(wifi_roots_provision(&w), WIFI_ROOTS_MODULE_ERR);
    CHECK_EQ(wifi_roots_present("root_b.der"), 0);  /* the partial is not trusted */
    /* the module still holds the OLD copy, not a 2-byte partial */
    int i = fs_find("root_b.der");
    CHECK(i >= 0 && fs[i].len == (int)sizeof old_b);
    CHECK(i >= 0 && !memcmp(fs[i].data, old_b, sizeof old_b));
    /* root_a and root_c, which had no prior copy, must hold no partial either */
    CHECK(fs_find("root_a.der") < 0);
    CHECK(fs_find("root_c.der") < 0);
    short_write = 0;
    /* once the short write clears, the next provision finishes the job */
    w = -1;
    CHECK_EQ(wifi_roots_provision(&w), WIFI_ROOTS_OK);
    CHECK_EQ(w, 3);
    CHECK_EQ(wifi_roots_count_present(), 3);
}

/* what is written is read back: a module that says yes to a write and has
 * something else then does not have the root, and it is not named */
static void t_read_back(void)
{
    int w = -1;

    module_reset();
    use_fake();
    wifi_roots_set_enabled(0);
    wifi_roots_set_enabled(1);
    forgets = "root_b.der";
    CHECK_EQ(wifi_roots_provision(&w), WIFI_ROOTS_MODULE_ERR);
    CHECK_EQ(w, 2);
    CHECK_EQ(writes, 3);
    CHECK(!wifi_roots_present("root_b.der") && wifi_roots_present("root_a.der") && wifi_roots_present("root_c.der"));
    CHECK(wifi_roots_ca_for_host("b.example") == 0);
    CHECK_STR(wifi_roots_ca_for_host("a.example"), "root_a.der");
}

/* ... and is not written to at every start for ever: three starts, then no
 * more until the row was OFF. The others are used all the time */
static void t_gives_up(void)
{
    struct wifi_roots_status s;

    module_reset();
    use_fake();
    wifi_roots_poll(0);
    forgets = "root_b.der";
    for (int start = 1; start <= 8; start++) {
        int o = opens_w;

        for (int i = 0; i < 5; i++)
            wifi_roots_poll(1);
        CHECK_EQ(opens_w - o, start == 1 ? 3 : start <= WIFI_ROOTS_TRIES ? 1 : 0);
        wifi_roots_status(&s);
        CHECK_EQ(s.result, start < WIFI_ROOTS_TRIES ? WIFI_ROOTS_MODULE_ERR : WIFI_ROOTS_GAVE_UP);
        CHECK(s.present == 2 && s.all == 3);
        CHECK_STR(wifi_roots_ca_for_host("a.example"), "root_a.der");
        CHECK(wifi_roots_ca_for_host("b.example") == 0);
        wifi_roots_lost();              /* the module off, and on again */
        if (start & 1) {                /* ... for another program: nothing of this one's is left */
            memset(g_present, 0, sizeof g_present);
            g_done = g_result = g_err = 0;
        }
    }
    /* one that is well at the start after its writing, and not at the next:
     * written again each time, and that ends too; the module's code is kept */
    wifi_roots_poll(0);
    write_err = SL_ERROR_FS_CORRUPTED_ERR;
    for (int start = 1; start <= 5; start++) {
        wifi_roots_poll(1);
        wifi_roots_status(&s);
        CHECK_EQ(s.err, SL_ERROR_FS_CORRUPTED_ERR);
        wifi_roots_lost();
    }
    write_err = 0;
    CHECK_EQ(s.result, WIFI_ROOTS_GAVE_UP);
    forgets = 0;
    wifi_roots_poll(0);
    for (int start = 1; start <= 5; start++) {
        int o = opens_w;

        fs[fs_slot("root_c.der")].data[0] ^= 1;
        wifi_roots_poll(1);
        CHECK_EQ(opens_w - o, start <= WIFI_ROOTS_TRIES ? 1 : 0);
        CHECK_EQ(wifi_roots_present("root_c.der"), start <= WIFI_ROOTS_TRIES || start == 5);
        wifi_roots_lost();
    }
    /* OFF and ON: tried again, and it goes */
    fs[fs_slot("root_c.der")].data[0] ^= 1;
    wifi_roots_poll(0);
    wifi_roots_poll(1);
    wifi_roots_status(&s);
    CHECK(s.result == WIFI_ROOTS_OK && s.present == 3 && s.err == 0);
    wifi_roots_poll(0);
}

static void t_power_loss_then_finish(void)
{
    int w = -1;
    module_reset();
    use_fake();
    wifi_roots_set_enabled(1);
    /* power lost on every close this call: nothing commits */
    power_loss = 1;
    CHECK_EQ(wifi_roots_provision(&w), WIFI_ROOTS_MODULE_ERR);
    CHECK_EQ(wifi_roots_count_present(), 0);
    /* the module holds no partial file (fail-safe kept the old state: none) */
    CHECK(fs_find("root_a.der") < 0);
    CHECK(fs_find("root_b.der") < 0);
    /* power restored: the next call finishes the job */
    power_loss = 0;
    w = -1;
    CHECK_EQ(wifi_roots_provision(&w), WIFI_ROOTS_OK);
    CHECK_EQ(w, 3);
    CHECK_EQ(wifi_roots_count_present(), 3);
}

static void t_eof_returns_error(void)
{
    /* M1: the read-back verify ends with a one-byte probe at offset der_len
     * to prove the stored file is not longer. Some real SimpleLink modules
     * answer a read that starts at the file length with a negative error
     * (SL_ERROR_FS_OFFSET_OUT_OF_RANGE), not 0. A correctly stored root must
     * still be accepted: the probe returning <= 0 means "nothing past the
     * end", only a positive byte count means the file is too long. */
    int w = -1;
    module_reset();
    use_fake();
    wifi_roots_set_enabled(1);
    read_eof_err = SL_ERROR_FS_OFFSET_OUT_OF_RANGE;   /* read past EOF errors */
    CHECK_EQ(wifi_roots_provision(&w), WIFI_ROOTS_OK);
    CHECK_EQ(w, 3);                     /* all three written and verified */
    CHECK_EQ(wifi_roots_count_present(), 3);
    /* idempotent: a second call reads them back as present, rewrites nothing */
    w = -1;
    CHECK_EQ(wifi_roots_provision(&w), WIFI_ROOTS_OK);
    CHECK_EQ(w, 0);
    CHECK_EQ(wifi_roots_count_present(), 3);
    CHECK_STR(wifi_roots_ca_for_host("a.example"), "root_a.der");
    read_eof_err = 0;
}

static void t_host_map(void)
{
    module_reset();
    use_fake();
    wifi_roots_set_enabled(1);
    int w = 0;
    wifi_roots_provision(&w);
    CHECK_STR(wifi_roots_ca_for_host("a.example"), "root_a.der");
    CHECK_STR(wifi_roots_ca_for_host("both.example"), "root_a.der");
    CHECK_STR(wifi_roots_ca_for_host("c.example"), "root_c.der");
    CHECK(wifi_roots_ca_for_host("unknown.example") == 0);     /* Let's Encrypt's root is not in this catalog */
    CHECK(wifi_roots_ca_for_host(0) == 0);
}

/* a host of the owner's own (Wavelog): Let's Encrypt's root, only when ON
 * and confirmed on the module; a known host keeps its own */
static void t_own_server(void)
{
    static const uint8_t der[] = { 0x30, 0x82, 1, 2, 3 }, other[] = { 0x30, 0x82, 4, 5 };
    static const struct wifi_root two[] = {
        { WIFI_ROOTS_ANY_HOST, der, sizeof der }, { "root_z.der", other, sizeof other },
    };
    static const struct wifi_root_host map[] = { { "z.example", "root_z.der" } };
    int w = 0;

    module_reset();
    wifi_roots_use(two, 2, map, 1);
    wifi_roots_set_enabled(1);
    CHECK(wifi_roots_ca_for_host("log.home.example") == 0);    /* not on the module yet */
    CHECK_EQ(wifi_roots_provision(&w), WIFI_ROOTS_OK);
    CHECK_STR(wifi_roots_ca_for_host("log.home.example"), WIFI_ROOTS_ANY_HOST);
    CHECK_STR(wifi_roots_ca_for_host("z.example"), "root_z.der");
    wifi_roots_lost();
    CHECK(wifi_roots_ca_for_host("log.home.example") == 0);
    wifi_roots_provision(&w);
    wifi_roots_set_enabled(0);
    CHECK(wifi_roots_ca_for_host("log.home.example") == 0);
}

static void t_lost_forgets(void)
{
    int w = 0;
    module_reset();
    use_fake();
    wifi_roots_set_enabled(1);
    wifi_roots_provision(&w);
    CHECK_EQ(wifi_roots_count_present(), 3);
    wifi_roots_lost();                  /* the module restarted */
    CHECK_EQ(wifi_roots_count_present(), 0);
    CHECK(wifi_roots_ca_for_host("a.example") == 0);
}

static void t_no_roots(void)
{
    int w = 7;
    module_reset();
    wifi_roots_use(0, 0, 0, 0);         /* an empty catalog, as a build with no roots embedded */
    wifi_roots_set_enabled(1);
    CHECK_EQ(wifi_roots_provision(&w), WIFI_ROOTS_NO_ROOTS);
    CHECK_EQ(w, 0);
    CHECK_EQ(opens_w, 0);
}

/* the row: OFF is one value of the byte's 256, the owner's; any other (never
 * asked, a settings file of another program) is ON */
static void t_wanted(void)
{
    for (int b = 0; b < 256; b++) {
        row = (uint8_t)b;
        CHECK_EQ(wifi_roots_wanted(), b != 0xa5);
    }
}

/* the real embedded catalog (wifi_roots_der.h), when this build has it */
static void t_embedded(void)
{
#ifdef WIFI_ROOTS_EMBED
    int n = -1;
    const struct wifi_root *r = wifi_roots_all(&n);   /* ensure() loads the embedded table */

    CHECK_EQ(n, 6);                     /* the six shipped roots (issue #108, LoTW) */
    CHECK(r != 0);
    CHECK_STR(r[0].module_name, "shackbox_isrg_root_x1.der");
    CHECK(r[0].der_len == 1391 && r[0].der[0] == 0x30);
    /* each a file that says whose it is */
    for (int i = 0; i < n; i++)
        CHECK(r[i].der && r[i].der_len > 0 && r[i].module_name && !strncmp(r[i].module_name, "shackbox_", 9));
    /* the host map points at a real root name */
    wifi_roots_set_enabled(1);
    /* nothing is present until provisioned, so ca_for_host is 0 even enabled */
    CHECK(wifi_roots_ca_for_host("api.weather.gov") == 0);
#endif
}

int main(void)
{
    t_embedded();
    t_wanted();
    t_disabled();
    t_provision_fresh();
    t_one_already_there();
    t_wrong_bytes_rewritten();
    t_wrong_size_rewritten();
    t_write_refused();
    t_short_write_keeps_old();
    t_read_back();
    t_gives_up();
    t_power_loss_then_finish();
    t_eof_returns_error();
    t_host_map();
    t_own_server();
    t_lost_forgets();
    t_no_roots();
    return check_done("test_wifi_roots");
}

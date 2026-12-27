/* LOG SEND: the owner's logins, sealed on the card: see logsend_login.h */
#include "cert_store.h"
#include "errors.h"
#include "fat.h"
#include "fat_wipe.h"
#include "lib.h"
#include "logsend_login.h"
#include "sd_paths.h"

/* ---- a login's fields ---- */

int ls_creds_asks(int svc, int f)
{
    static const uint8_t asks[LSVC_N] = {
        [LSVC_QRZ] = 1 << LCF_SECRET,
        [LSVC_EQSL] = 1 << LCF_USER | 1 << LCF_SECRET,
        [LSVC_CLUBLOG] = 1 << LCF_USER | 1 << LCF_SECRET,
        [LSVC_HAMQTH] = 1 << LCF_SECRET,
        [LSVC_WAVELOG] = 1 << LCF_SERVER | 1 << LCF_SECRET | 1 << LCF_PROFILE,
    };

    return svc > LSVC_LOTW && svc < LSVC_N && f >= 0 && f < LCF_N ? asks[svc] >> f & 1 : 0;
}

char *ls_creds_field(struct ls_creds *c, int f, int *size)
{
    char *const at[LCF_N] = { c->server, c->user, c->secret, c->profile };
    static const uint8_t n[LCF_N] = { sizeof c->server, sizeof c->user, sizeof c->secret, sizeof c->profile };

    *size = n[f];
    return at[f];
}

int ls_creds_wrong(int svc, const struct ls_creds *c)
{
    struct ls_server v;

    for (int f = 0; f < LCF_N; f++) {
        const char *const at[LCF_N] = { c->server, c->user, c->secret, c->profile };
        const char *t = at[f];

        if (!ls_creds_asks(svc, f))
            continue;
        if (!t[0])
            return f;
        if (f == LCF_SERVER && !ls_server_read(t, &v))
            return f;
        if (f == LCF_USER && svc == LSVC_CLUBLOG && !strchr(t, '@'))
            return f;
        /* a key it makes for this, never the account's password */
        if (f == LCF_SECRET && svc == LSVC_HAMQTH && strncmp(t, "hqk_", 4))
            return f;
        for (int i = 0; t[i]; i++)
            if (t[i] < ' ' || t[i] > '~' || (t[i] == ' ' && (f != LCF_SECRET || svc == LSVC_HAMQTH || svc == LSVC_QRZ)) ||
                (f == LCF_PROFILE && (t[i] < '0' || t[i] > '9')))
                return f;
    }
    return -1;
}

void ls_creds_login(int svc, const struct ls_creds *c, const char *prog_key, struct ls_login *out)
{
    memset(out, 0, sizeof *out);
    out->user = c->user;
    out->secret = c->secret;
    out->server = c->server;
    out->profile = svc == LSVC_CLUBLOG ? c->call : c->profile;
    out->prog_key = prog_key;
}

int ls_logins_true(const struct ls_logins *l, const struct ls_logins_head *h)
{
    for (int i = 0; i < LSVC_N; i++)
        if (memcmp(l->of[i].call, h->call[i], sizeof h->call[i]))
            return 0;
    return 1;
}

/* ---- the file ----
 *
 *   0 "SBLG"  4 version 1  5..7 0  8 its number (little-endian)
 *  12 the calls, 16 bytes each (16 zeros: no login; the one of LoTW is none)
 * 108 crc32 of all the rest of the file
 * 112 the sealed part ("SBXK", crates/tq8 seal.rs) */

_Static_assert(LS_LOGINS_HEAD == 12 + LSVC_N * 16 + 4, "the head's length");
_Static_assert(sizeof(struct ls_logins) < 1700, "sealed, it is one of LS_LOGINS_FILE_MAX");

static uint32_t get32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        p[i] = (uint8_t)(v >> (8 * i));
}

static uint32_t sum(const uint8_t *file, uint32_t n)
{
    return crc32_more(crc32(file, LS_LOGINS_HEAD - 4), file + LS_LOGINS_HEAD, n - LS_LOGINS_HEAD);
}

int ls_logins_read(const uint8_t *file, uint32_t n, struct ls_logins_head *h)
{
    memset(h, 0, sizeof *h);
    if (n <= LS_LOGINS_HEAD + 4 || n > LS_LOGINS_FILE_MAX || memcmp(file, "SBLG\1\0\0\0", 8) ||
        memcmp(file + LS_LOGINS_HEAD, "SBXK", 4) || get32(file + LS_LOGINS_HEAD - 4) != sum(file, n))
        return 0;
    h->seq = get32(file + 8);
    for (int i = 0; i < LSVC_N; i++)
        memcpy(h->call[i], file + 12 + i * 16, 16);
    return LS_LOGINS_HEAD;
}

int ls_logins_head(const struct ls_logins *l, uint32_t seq, uint8_t *file)
{
    memset(file, 0, LS_LOGINS_HEAD);
    memcpy(file, "SBLG\1", 5);
    put32(file + 8, seq);
    for (int i = 0; i < LSVC_N; i++)
        memcpy(file + 12 + i * 16, l->of[i].call, 16);
    return LS_LOGINS_HEAD;
}

void ls_logins_sum(uint8_t *file, uint32_t n)
{
    put32(file + LS_LOGINS_HEAD - 4, sum(file, n));
}

/* ---- the card ---- */

static const char *const names[2] = LOGSEND_LOGIN_FILES;
static uint8_t two[LS_LOGINS_FILE_MAX] __attribute__((aligned(4)));     /* sealed, as on the card */

/* file @i into @to: 1 whole, 0 none or damaged, -1 the card */
static int one(uint32_t dir, int i, uint8_t *to, uint32_t *n, struct ls_logins_head *h)
{
    uint32_t cl, size;
    int r = fat_find_in(dir, names[i], 0, &cl, &size);

    if (r)
        return r == E_NOFILE ? 0 : -1;
    if (!size || size > LS_LOGINS_FILE_MAX)
        return 0;
    if (fat_load(cl, size, to, LS_LOGINS_FILE_MAX))
        return -1;
    *n = size;
    return ls_logins_read(to, size, h) != 0;
}

/* the newest into @to; *@i which of the two it is, -1 neither */
static int newest(uint32_t dir, uint8_t *to, uint32_t *n, struct ls_logins_head *h, int *i)
{
    struct ls_logins_head o;
    uint32_t on;
    int a = one(dir, 0, to, n, h), b;

    *i = a > 0 ? 0 : -1;
    if (a < 0 || (b = one(dir, 1, two, &on, &o)) < 0)
        return -1;
    if (b && (!a || (int32_t)(o.seq - h->seq) > 0)) {
        memcpy(to, two, on);
        *n = on;
        *h = o;
        *i = 1;
    }
    return 0;
}

int ls_logins_load(uint8_t *file, uint32_t *n, struct ls_logins_head *h)
{
    uint32_t dir;
    int r = cert_store_card_dir(0, &dir), i;

    memset(h, 0, sizeof *h);
    *n = 0;
    if (r)
        return r == E_NOFILE ? 1 : -1;
    if (newest(dir, file, n, h, &i))
        return -1;
    if (i < 0)
        memset(h, 0, sizeof *h);
    return i < 0;
}

int ls_logins_save(const uint8_t *file, uint32_t n)
{
    static uint8_t was[LS_LOGINS_FILE_MAX] __attribute__((aligned(4)));
    struct ls_logins_head h;
    uint32_t dir, k = 0;
    int i, to, r;

    if (n > LS_LOGINS_FILE_MAX || cert_store_card_dir(1, &dir) || newest(dir, was, &k, &h, &i))
        return -1;
    to = i == 0;                        /* the other one: none, or an older one's rests */
    if ((r = fat_wipe(dir, names[to])) && r != E_NOFILE)
        return -1;
    memcpy(was, file, n);               /* whole sectors, aligned */
    if (fat_done(fat_write(dir, names[to], was, n, 0x5D97, 0)) || one(dir, to, two, &k, &h) != 1 || k != n ||
        memcmp(two, file, n))
        return -1;
    if (i < 0)
        return 0;
    r = fat_wipe(dir, names[i]);
    return r && r != E_NOFILE;
}

int ls_logins_forget(void)
{
    uint32_t dir;
    int r = cert_store_card_dir(0, &dir), bad = 0;

    if (r)
        return r == E_NOFILE ? 0 : -1;
    for (int i = 0; i < 2; i++)
        if ((r = fat_wipe(dir, names[i])) && r != E_NOFILE)
            bad = -1;
    return bad;
}

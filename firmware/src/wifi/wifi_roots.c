/* Root-certificate provisioning for the Wi-Fi module's TLS (issue #108).
 * See wifi_roots.h for what this is, why it is OFF by default, and the rule
 * that it only ADDS trust anchors and never disables or weakens a check. */

#define LOG_TAG "roots"
#include "launch.h"
#include "log.h"
#include "settings.h"
#include "wifi_roots.h"
#include <ti/drivers/net/wifi/simplelink.h>    /* also pulls <string.h>: strcmp, memcmp */

/* The catalog shipped embedded in this build (generated from the pinned
 * roots by tools/build_ca_bundle.py --c-header). Compiled in only when the
 * owner's build asks for it, so the default build carries no roots and no
 * extra flash. The host tests inject their own catalog with wifi_roots_use. */
#ifdef WIFI_ROOTS_EMBED
#include "wifi_roots_der.h"
#else
static const struct wifi_root wifi_roots_embedded[1];     /* unused; count 0 */
#define WIFI_ROOTS_EMBEDDED_N 0
static const struct wifi_root_host wifi_roots_hosts_embedded[1];
#define WIFI_ROOTS_HOSTS_EMBEDDED_N 0
#endif

/* nonzero only once the owner has opted in (see the header). */
#ifndef WIFI_ROOTS_ENABLE
#define WIFI_ROOTS_ENABLE 0
#endif

/* provisionings that wrote, or tried to, since the row's ON */
#ifndef WIFI_ROOTS_KEPT                         /* (the tests have no such block) */
#define WIFI_ROOTS_KEPT LAUNCH_KEPT(LAUNCH_BLOCK)
#endif
static uint32_t tries(void) { return launch_kept_get(WIFI_ROOTS_KEPT); }
static void tries_are(uint32_t n)
{
    if (n != tries())
        launch_kept_put(WIFI_ROOTS_KEPT, n);
}

static int g_enabled = WIFI_ROOTS_ENABLE;

static const struct wifi_root *g_roots;
static int g_nroots;
static const struct wifi_root_host *g_hosts;
static int g_nhosts;
static int g_init;
static uint8_t g_present[WIFI_ROOTS_MAX];       /* 1 = confirmed on the module */
static int g_done;                              /* provisioned, well or not, since the start or the row's ON */
static volatile int g_result = WIFI_ROOTS_DISABLED, g_err;

static void failed(int code)
{
    if (!g_err)
        g_err = code;
}

static void ensure(void)
{
    if (g_init)
        return;
    g_init = 1;
    g_roots = wifi_roots_embedded;
    g_nroots = WIFI_ROOTS_EMBEDDED_N;
    g_hosts = wifi_roots_hosts_embedded;
    g_nhosts = WIFI_ROOTS_HOSTS_EMBEDDED_N;
    if (g_nroots > WIFI_ROOTS_MAX)
        g_nroots = WIFI_ROOTS_MAX;
    for (int i = 0; i < WIFI_ROOTS_MAX; i++)
        g_present[i] = 0;
}

void wifi_roots_use(const struct wifi_root *roots, int n,
                    const struct wifi_root_host *hosts, int nh)
{
    g_init = 1;
    g_roots = roots;
    g_nroots = n < 0 ? 0 : (n > WIFI_ROOTS_MAX ? WIFI_ROOTS_MAX : n);
    g_hosts = hosts;
    g_nhosts = nh < 0 ? 0 : nh;
    tries_are(0);
    for (int i = 0; i < WIFI_ROOTS_MAX; i++)
        g_present[i] = 0;
}

int wifi_roots_enabled(void)
{
    return g_enabled;
}

void wifi_roots_set_enabled(int on)
{
    g_enabled = on ? 1 : 0;
    if (!on)
        tries_are(0);
}

const struct wifi_root *wifi_roots_all(int *count)
{
    ensure();
    if (count)
        *count = g_nroots;
    return g_roots;
}

static int root_index(const char *module_name)
{
    ensure();
    for (int i = 0; i < g_nroots; i++)
        if (g_roots[i].module_name && !strcmp(g_roots[i].module_name, module_name))
            return i;
    return -1;
}

int wifi_roots_present(const char *module_name)
{
    int i;

    if (!module_name)
        return 0;
    i = root_index(module_name);
    return i >= 0 && g_present[i];
}

int wifi_roots_count_present(void)
{
    int n = 0;

    ensure();
    for (int i = 0; i < g_nroots; i++)
        if (g_present[i])
            n++;
    return n;
}

const char *wifi_roots_ca_for_host(const char *host)
{
    ensure();
    if (!g_enabled || !host)
        return 0;
    for (int i = 0; i < g_nhosts; i++) {
        if (g_hosts[i].host && !strcmp(g_hosts[i].host, host)) {
            const char *name = g_hosts[i].module_name;
            /* only when the module is confirmed to hold that root, so a caller
             * never attaches a CA file the module lacks */
            return wifi_roots_present(name) ? name : 0;
        }
    }
    /* a server of the owner's own (Wavelog): its certificate is checked
     * against Let's Encrypt's root, or, being another's, it is refused */
    return wifi_roots_present(WIFI_ROOTS_ANY_HOST) ? WIFI_ROOTS_ANY_HOST : 0;
}

void wifi_roots_lost(void)
{
    ensure();
    for (int i = 0; i < WIFI_ROOTS_MAX; i++)
        g_present[i] = 0;
    g_done = 0;
    if (g_result != WIFI_ROOTS_DISABLED)
        g_result = WIFI_ROOTS_WAITING;
}

/* Does the module already hold exactly this root? Read it back in small
 * chunks and compare; the stored file must be the same bytes and the same
 * length (a byte past the end means it is longer). Opens for read only; any
 * module error or mismatch means "no". */
static int read_matches(const struct wifi_root *r)
{
    _u32 tok = 0;
    _i32 h;
    uint8_t tmp[128];
    int off = 0;
    int ok = 1;

    h = sl_FsOpen((const _u8 *)r->module_name, SL_FS_READ, &tok);
    if (h < 0)
        return 0;                               /* not there (or unreadable) */
    while (off < r->der_len) {
        int chunk = r->der_len - off;
        _i32 got;

        if (chunk > (int)sizeof tmp)
            chunk = (int)sizeof tmp;
        got = sl_FsRead(h, (_u32)off, tmp, (_u32)chunk);
        if (got != chunk || memcmp(tmp, r->der + off, (unsigned)chunk) != 0) {
            ok = 0;
            break;
        }
        off += chunk;
    }
    if (ok) {
        /* Must be exactly der_len long: nothing may read back past the end.
         * A one-byte probe at offset der_len returns 0 at end-of-file, or on
         * some modules a negative error (e.g. SL_ERROR_FS_OFFSET_OUT_OF_RANGE)
         * which also means "nothing there". Only a POSITIVE count means a byte
         * exists past der_len, i.e. the stored file is longer -> mismatch. */
        if (sl_FsRead(h, (_u32)r->der_len, tmp, 1) > 0)
            ok = 0;
    }
    sl_FsClose(h, 0, 0, 0);
    return ok;
}

/* Abort signature for sl_FsClose: 'A', length 1, discards the fail-safe file
 * so the module keeps its previous copy (TI convention, fs.h). */
static const _u8 WIFI_ROOTS_ABORT_SIG = 'A';

/* Write one root, fail-safe. Returns 1 if the write and close reported
 * success (the read-back verify is done by the caller). On any write error or
 * short write the fail-safe file is ABORTED, not closed normally, so a
 * partial/empty copy can never commit over a previously-good root. */
static int write_root(const struct wifi_root *r)
{
    _u32 tok = 0;
    _i32 h, w;
    _i16 c;

    h = sl_FsOpen((const _u8 *)r->module_name,
                  SL_FS_CREATE | SL_FS_OVERWRITE | SL_FS_CREATE_FAILSAFE |
                      SL_FS_CREATE_MAX_SIZE(r->der_len),
                  &tok);
    if (h < 0) {
        LOGW("open %s: %ld", r->module_name, (long)h);
        failed((int)h);
        return 0;
    }
    w = sl_FsWrite(h, 0, (_u8 *)r->der, r->der_len);
    if (w != r->der_len) {
        /* the write failed or short-wrote: abort so the old copy stands */
        sl_FsClose(h, 0, &WIFI_ROOTS_ABORT_SIG, 1);
        LOGW("write %s: w=%ld (aborted)", r->module_name, (long)w);
        failed(w < 0 ? (int)w : 0);
        return 0;
    }
    c = sl_FsClose(h, 0, 0, 0);     /* commit the fail-safe copy */
    if (c != 0) {
        LOGW("close %s: c=%ld", r->module_name, (long)c);
        failed(c);
        return 0;
    }
    return 1;
}

enum wifi_roots_result wifi_roots_provision(int *written)
{
    int wrote = 0;
    int err = 0;
    int may = tries() < WIFI_ROOTS_TRIES, tried = 0;

    ensure();
    if (may)
        g_err = 0;                              /* else the last try's is still why */
    if (written)
        *written = 0;
    if (!g_enabled)
        return WIFI_ROOTS_DISABLED;
    if (g_nroots <= 0)
        return WIFI_ROOTS_NO_ROOTS;

    for (int i = 0; i < g_nroots; i++) {
        const struct wifi_root *r = &g_roots[i];

        if (!r->module_name || !r->der || r->der_len == 0) {
            err = 1;
            continue;
        }
        if (read_matches(r)) {                  /* already there, same bytes */
            g_present[i] = 1;
            continue;
        }
        if (!may) {
            err = 1;
            continue;
        }
        if (!tried++)                           /* before it: a power that goes in the middle, or a crash, counts */
            tries_are(tries() + 1);
        if (!write_root(r)) {                   /* a power loss or a module error */
            err = 1;
            continue;                           /* the old copy (if any) stands */
        }
        if (read_matches(r)) {                  /* verify what we wrote */
            g_present[i] = 1;
            wrote++;
        } else {
            err = 1;                            /* wrote but cannot read it back */
            LOGW("%s: written, but it does not read back the same", r->module_name);
        }
    }
    if (written)
        *written = wrote;
    if (err)
        return tries() >= WIFI_ROOTS_TRIES ? WIFI_ROOTS_GAVE_UP : WIFI_ROOTS_MODULE_ERR;
    LOGI("roots on the module: %d/%d", wifi_roots_count_present(), g_nroots);
    return WIFI_ROOTS_OK;
}

int wifi_roots_wanted(void)
{
    uint8_t b;

    SETTINGS_FIELD(wifi_roots, &b);
    return b != WIFI_ROOTS_OFF;         /* ON with Wi-Fi unless turned OFF (Bruce, 2026-12-27: 6 of 6 taken by the chip) */
}

void wifi_roots_poll(int want)
{
    int wrote = 0;

    wifi_roots_set_enabled(want);
    if (!want) {
        g_done = 0;
        g_result = WIFI_ROOTS_DISABLED;
        g_err = 0;
        return;
    }
    if (g_done)
        return;
    g_done = 1;
    g_result = wifi_roots_provision(&wrote);
    if (g_result == WIFI_ROOTS_MODULE_ERR || g_result == WIFI_ROOTS_GAVE_UP)
        LOGW("only %d/%d roots are on the module (%d)%s", wifi_roots_count_present(), g_nroots, g_err,
             g_result == WIFI_ROOTS_GAVE_UP ? "; not written again before OFF and ON" : "");
    else if (wrote)
        LOGI("%d root certificates written to the module's storage", wrote);
}

void wifi_roots_status(struct wifi_roots_status *s)
{
    s->present = wifi_roots_count_present();
    wifi_roots_all(&s->all);
    s->result = g_result;
    s->err = g_err;
}

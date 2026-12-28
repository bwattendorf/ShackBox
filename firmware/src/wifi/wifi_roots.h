/* Root-certificate provisioning for the Wi-Fi module's TLS (issue #108).
 *
 * Why: ShackBox's HTTPS clients (LOG SEND, the site / online update, WEATHER,
 * SWPC, the Winlink gateway list, PSKReporter retrieve, wspr.live, DVRef) run
 * on the IC-705's TI SimpleLink Wi-Fi module, which checks a server against
 * the root certificate it is told to use, a file of its own. This writes the
 * public roots (DER) to the module's own serial-flash file system;
 * tcp_stream.c names the one for its host on a link that must be checked
 * (TCP_STREAM_TLS: LOG SEND, the Winlink gateway list). The links that may
 * stay unchecked (TCP_STREAM_TLS_UNCHECKED: WEATHER, the online update) name
 * none and are as they were.
 *
 * The roots, their hosts and their pins come from the PC research
 * (docs/cloud/root-certs.md, tools/ca_roots/roots.json); the embedded DER
 * table (wifi_roots_der.h) is generated from them by
 * `tools/build_ca_bundle.py --c-header`.
 *
 * ON UNLESS TURNED OFF (Bruce, 2026-12-27, once a radio's module had taken
 * all six; OFF as delivered before that). SET > WLAN Set > Root certificates
 * (settings.h wifi_roots) turns it OFF, and the Wi-Fi task follows with
 * wifi_roots_poll(). While OFF nothing is written to the module, no CA file
 * is named and the live TLS path in tcp_stream.c is byte-for-byte unchanged
 * (tests/test_tls_roots.c). Turned OFF again, the files stay on the module
 * and nothing names them.
 *
 * This module NEVER disables or weakens certificate verification. It only
 * ADDS trust anchors; domain-name verification stays on, and a server the
 * module cannot verify is still refused by tcp_stream.c as before.
 *
 * The Wi-Fi task (wifi.c) alone calls SimpleLink, so wifi_roots_provision()
 * and wifi_roots_lost() run there. The lookups are read-only and callable
 * from the task that opens a connection. */
#ifndef WIFI_ROOTS_H
#define WIFI_ROOTS_H

#include <stdint.h>

/* A root certificate to write to the module. */
struct wifi_root {
    const char *module_name;    /* DER file name on the module, e.g. "shackbox_isrg_root_x1.der" */
    const uint8_t *der;         /* the certificate in DER form */
    uint16_t der_len;
};

#define WIFI_ROOTS_ANY_HOST "shackbox_isrg_root_x1.der"   /* Let's Encrypt's */

/* Most roots this build can hold (the shipped set is six; issue #108). */
#define WIFI_ROOTS_MAX 16

/* nonzero only once the owner has opted in (the SET row, through
 * wifi_roots_poll; or wifi_roots_set_enabled(1)). 0 by default: nothing is
 * written to the module and no CA file is named, so tcp_stream.c behaves
 * exactly as before. */
int wifi_roots_enabled(void);
void wifi_roots_set_enabled(int on);

/* The roots shipped with this build. *@count gets how many (0 unless the
 * generated DER table is embedded, -DWIFI_ROOTS_EMBED). */
const struct wifi_root *wifi_roots_all(int *count);

/* The module DER file name a host needs (its primary root), for
 * SL_SO_SECURE_FILES_CA_FILE_NAME. A host that is not known (the owner's own
 * Wavelog server): WIFI_ROOTS_ANY_HOST; the module checks the certificate and
 * the name as for any other, so one signed by anybody else is refused.
 * Returns 0 when disabled, or that root is not confirmed present on the module this session, so
 * a caller never attaches a file the module does not hold. */
const char *wifi_roots_ca_for_host(const char *host);

/* 1 if a shipped root with this module file name is confirmed on the module
 * (written and read back, or found there, this session). */
int wifi_roots_present(const char *module_name);

/* How many shipped roots are confirmed present on the module now. */
int wifi_roots_count_present(void);

enum wifi_roots_result {
    WIFI_ROOTS_DISABLED = 0,    /* off: nothing done */
    WIFI_ROOTS_OK,              /* every shipped root is present on the module */
    WIFI_ROOTS_NO_ROOTS,        /* enabled, but no roots embedded in this build */
    WIFI_ROOTS_MODULE_ERR,      /* the module refused a write, read or verify */
    WIFI_ROOTS_GAVE_UP,         /* the same, at WIFI_ROOTS_TRIES starts: nothing is written any more */
    WIFI_ROOTS_WAITING,         /* ON, and the module has not been asked yet (Wi-Fi off, starting) */
};

/* The Wi-Fi task, every turn while the module runs: @want the SET row. Turned
 * ON, or the module started with it ON: the roots provisioned, once; a
 * failure is not tried again before the next start or the row's next ON. And
 * no more than WIFI_ROOTS_TRIES times is anything written: a module that does
 * not keep a root would be written to at every start. After that they are
 * only read, those that are there are used, and it says GAVE_UP, until the
 * row was OFF, or the radio was (every program that is started starts the
 * module anew: the count goes from one to the next, launch.h
 * launch_kept_get). OFF: not one call to the module. */
#define WIFI_ROOTS_TRIES 3
void wifi_roots_poll(int want);
/* any task: 1 the SET row is ON (settings.h: that one value only) */
int wifi_roots_wanted(void);

/* any task: how it stands, for the SET row and LOG SEND */
struct wifi_roots_status {
    int result;                 /* enum wifi_roots_result */
    int present, all;           /* of the shipped roots, those confirmed on the module */
    int err;                    /* the module's first error code, 0 none */
};
void wifi_roots_status(struct wifi_roots_status *s);

/* The Wi-Fi task only. Write every shipped root the module does not already
 * hold, idempotent and verified by reading it back. The write is fail-safe
 * (SL_FS_CREATE_FAILSAFE): a power loss mid-write leaves the module's previous
 * copy (or none), never a usable partial file, and the next call finishes the
 * job. A root is marked present only after its full bytes read back equal.
 * *@written (if not 0) gets the count actually written this call. Does NOTHING
 * and returns WIFI_ROOTS_DISABLED when disabled. */
enum wifi_roots_result wifi_roots_provision(int *written);

/* The Wi-Fi task: the module stopped. What was confirmed present is
 * forgotten, and the next wifi_roots_poll checks it again. */
void wifi_roots_lost(void);

/* Point the module at a catalog of roots and their host map. The embedded
 * table is used by default; the firmware could later load DER from the card
 * instead, and the host tests inject a small catalog. Clears the present
 * record. @roots/@n and @hosts/@nh may be 0/0. */
struct wifi_root_host {
    const char *host;
    const char *module_name;
};
void wifi_roots_use(const struct wifi_root *roots, int n,
                    const struct wifi_root_host *hosts, int nh);

#endif

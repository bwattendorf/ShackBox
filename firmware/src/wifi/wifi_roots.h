/* Root-certificate provisioning for the Wi-Fi module's TLS (issue #108).
 *
 * Why: ShackBox's HTTPS clients (the site / online update, WEATHER, SWPC,
 * the Winlink gateway list, PSKReporter retrieve, wspr.live, DVRef) run on
 * the IC-705's TI SimpleLink Wi-Fi module, which checks a server against the
 * root certificates it holds. Today it holds none of the roots those hosts
 * chain to, so tcp_stream.c reports TLS "server NOT checked" and the WEATHER
 * page keeps an unchecked link (TCP_STREAM_TLS_UNCHECKED). This module writes
 * the public roots (DER) to the module's own serial-flash file system, so the
 * module can verify the server and the unchecked path can be retired.
 *
 * The roots, their hosts and their pins come from the PC research
 * (docs/cloud/root-certs.md, tools/ca_roots/roots.json); the embedded DER
 * table (wifi_roots_der.h) is generated from them by
 * `tools/build_ca_bundle.py --c-header`.
 *
 * OFF BY DEFAULT. Writing to the module's storage changes a device the owner
 * paid for, and whether a user CA file alone verifies on this module (or the
 * TI-signed catalog check must also be disabled) is unconfirmed until it runs
 * on Bruce's radio. So nothing here writes to the module or attaches a CA
 * file unless the owner opts in: wifi_roots_enabled() is 0 until a build sets
 * WIFI_ROOTS_ENABLE=1 or a SET toggle calls wifi_roots_set_enabled(1). While
 * disabled the live TLS path in tcp_stream.c is byte-for-byte unchanged.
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
    const char *module_name;    /* DER file name on the module, e.g. "isrg_root_x1.der" */
    const uint8_t *der;         /* the certificate in DER form */
    uint16_t der_len;
};

/* Most roots this build can hold (the shipped set is five; issue #108). */
#define WIFI_ROOTS_MAX 16

/* nonzero only once the owner has opted in (build -DWIFI_ROOTS_ENABLE=1, or
 * wifi_roots_set_enabled(1)). 0 by default: nothing is written to the module
 * and no CA file is named, so tcp_stream.c behaves exactly as before. */
int wifi_roots_enabled(void);
void wifi_roots_set_enabled(int on);    /* the owner's opt-in (a SET toggle) */

/* The roots shipped with this build. *@count gets how many (0 unless the
 * generated DER table is embedded, -DWIFI_ROOTS_EMBED). */
const struct wifi_root *wifi_roots_all(int *count);

/* The module DER file name a host needs (its primary root), for
 * SL_SO_SECURE_FILES_CA_FILE_NAME. Returns 0 when disabled, the host is not
 * known, or that root is not confirmed present on the module this session, so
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
};

/* The Wi-Fi task only. Write every shipped root the module does not already
 * hold, idempotent and verified by reading it back. The write is fail-safe
 * (SL_FS_CREATE_FAILSAFE): a power loss mid-write leaves the module's previous
 * copy (or none), never a usable partial file, and the next call finishes the
 * job. A root is marked present only after its full bytes read back equal.
 * *@written (if not 0) gets the count actually written this call. Does NOTHING
 * and returns WIFI_ROOTS_DISABLED when disabled. */
enum wifi_roots_result wifi_roots_provision(int *written);

/* The module's files are gone (it restarted): forget what was confirmed
 * present so the next provision checks and writes again. */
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

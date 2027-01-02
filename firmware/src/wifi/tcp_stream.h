/* One long TCP connection both ways (tcp_stream.c), for Winlink: the CMS
 * "telnet" session (plain TCP, cms.winlink.org port 8772) and the
 * gateway list's HTTPS request (api.winlink.org port 443). tcp_client.h
 * is for short request-and-answer exchanges; this one stays open and
 * carries bytes both ways until either side closes.
 *
 * The asking task (the remote task: wl_run.c) opens it, writes and reads
 * through two rings (TCP_STREAM_RING bytes each, from the heap while it
 * is open) and closes it; the Wi-Fi task, which alone calls SimpleLink,
 * does the rest in tcp_stream_poll(): the name looked up (the NWP's DNS
 * client), a non-blocking socket, the connection, then the rings to and
 * from the socket. One connection at a time. For shackbox.app alone (the
 * online update) there is a second way to the address when the network's name
 * server fails: a question of our own to 1.1.1.1, then to 8.8.8.8 (#297).
 *
 * Secure (TLS 1.2, done by the Wi-Fi module itself): the server's
 * certificate is checked by the module against its own store of root
 * certificates and its name against @host. With SET > WLAN Set > Root
 * certificates ON (wifi_roots.h; ON unless turned OFF) a TCP_STREAM_TLS link also
 * names the root certificate of ours for its host, which adds one to trust
 * and takes no check away. A connection the module made WITHOUT that check (no
 * known root, a date error: the module's clock is set from @utc first,
 * the GPS's time) is closed before a byte is sent and reported as
 * TCPS_NOT_VERIFIED, so a secret (the Winlink API key) never goes over
 * an unchecked link. The one exception: @secure TCP_STREAM_TLS_UNCHECKED
 * (the WEATHER page and the online update, whose files are signed; Bruce
 * 2026-12-23, issue #108; it never names a root of ours) keeps a link the
 * module made without the check (SL_ERROR_BSD_ESECSNOVERIFY, no root given)
 * and says so in tcp_stream_checked(); every other failure is still refused.
 * TCP_STREAM_TLS is also TCPS_NOT_VERIFIED, and not even connected, when the
 * module refuses an option of the check (TLS 1.2, the name, the root), when
 * its clock could not be set or no @utc is known; and when it answers only
 * that it is connected (EISCONN). NOT TRIED ON A RADIO: the module's TLS and its
 * certificate store have not been used yet (docs/WINLINK.md).
 *
 * Nothing here logs the bytes that pass through it, and its rings are zeros
 * before they go back to the heap. */
#ifndef TCP_STREAM_H
#define TCP_STREAM_H

#include <stdint.h>

#define TCP_STREAM_RING     4096
#define TCP_STREAM_HOST_MAX 63
#define TCP_STREAM_CONNECT_MS 30000     /* the name and the connection, at most */

enum tcp_stream_state {
    TCPS_IDLE,                          /* not open */
    TCPS_OPENING,                       /* the name, the connection (and TLS) */
    TCPS_OPEN,                          /* bytes both ways */
    TCPS_CLOSED,                        /* the peer closed: what came is still read */
    TCPS_NO_NET,                        /* no network address (Wi-Fi off or not joined) */
    TCPS_NO_HOST,                       /* the name not found */
    TCPS_NO_SOCKET,
    TCPS_REFUSED,                       /* the connection refused or failed */
    TCPS_NOT_VERIFIED,                  /* TLS: the server not checked: closed, nothing sent */
    TCPS_BROKEN,                        /* the connection broke */
    TCPS_TIMEOUT,
    TCPS_NO_MEM,                        /* no heap for the rings */
};

/* the asking task. 0 started (rings taken); -1 one is open already (close
 * it first), a bad argument, or no heap (tcp_stream_state: TCPS_NO_MEM).
 * @utc: Unix seconds for the module's clock before a secure connection,
 * 0 none (then TCP_STREAM_TLS is refused) */
#define TCP_STREAM_PLAIN 0
#define TCP_STREAM_TLS 1                /* the server checked, or refused */
#define TCP_STREAM_TLS_UNCHECKED 2      /* also kept unchecked: no secrets over it */
int tcp_stream_open(const char *host, uint16_t port, int secure, uint32_t utc);
/* the open link's server checked: 1; 0 not TLS, or TLS kept unchecked */
int tcp_stream_checked(void);
/* the address this link goes or went to, the first number highest; 0 the
 * name not looked up. One that is not the host's is a wrong DNS answer */
uint32_t tcp_stream_address(void);
/* where it is; *@err the module's code of a failure (0 none), if @err */
enum tcp_stream_state tcp_stream_state(int *err);
/* bytes into the send ring: those taken (0 when full or not open) */
int tcp_stream_write(const uint8_t *data, int n);
/* bytes from the receive ring: those read */
int tcp_stream_read(uint8_t *out, int cap);
/* bytes written and not yet given to the module */
int tcp_stream_unsent(void);
/* the asking task: closed, the rings back to the heap once the Wi-Fi task
 * has let go of them (at its next turn); IDLE after */
void tcp_stream_close(void);
const char *tcp_stream_name(enum tcp_stream_state s);
/* what a module's code (tcp_stream_state's *@err) says about the server's
 * certificate. Whichever it is, nothing was sent */
enum tcp_stream_cert {
    TCPS_CERT_NONE,                     /* it is not about TLS */
    TCPS_CERT_NO_ROOT,                  /* -453: connected with nothing checked: no root to check by */
    TCPS_CERT_FILE,                     /* -454, -456: the root's file is not there, or not one */
    TCPS_CERT_LIST,                     /* -468: the root is not in the module's own signed list of known ones */
    TCPS_CERT_SIGNER,                   /* -688, -655: another root than the one named signed it */
    TCPS_CERT_DATE,                     /* -461, -650, -651: over, or not yet good, by the module's clock */
    TCPS_CERT_NAME,                     /* -469, -722: it is for another name */
    TCPS_CERT_REVOKED,                  /* -467 */
    TCPS_CERT_OTHER                     /* any other code of the TLS layer */
};
enum tcp_stream_cert tcp_stream_cert(int err);
const char *tcp_stream_cert_say(int err);       /* in words, for the log */
/* the root certificate of ours the last link named to the module, 0 none */
const char *tcp_stream_ca(void);

/* the Wi-Fi task */
int tcp_stream_poll(int have_ip);       /* 1 if bytes moved: again soon */
void tcp_stream_lost(void);             /* the module stopped: its sockets gone */

#endif

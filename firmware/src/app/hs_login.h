/* SET > Hotspot Passwords' TEST (#267): one login to a DMR master, to see
 * whether it takes the password, and out again. The login's steps are
 * hbp.h's (struct hbl), on a socket of its own (udp_peer.h peer
 * HS_LOGIN_PEER); DV GW's link, its settings and its calls are not touched.
 * It ends where the master takes or refuses the password: the setup
 * (RPTC) is never sent, so nothing is linked and no call comes or goes.
 * Only a touch of TEST starts one; refused while LINK is on (the master
 * would see the same DMR ID twice and may drop the hotspot).
 *
 * The password goes to @host alone, as the answer to its challenge (a
 * salted SHA-256), and is wiped here as soon as the login ends. Nothing in
 * this file logs. The GUI task's; the datagrams come from the Wi-Fi task. */
#ifndef HS_LOGIN_H
#define HS_LOGIN_H

#include <stdint.h>

#define HS_LOGIN_PEER 6                 /* udp_peer.h's last */

enum { HLT_IDLE, HLT_RUNNING, HLT_OK, HLT_FAILED };
enum {                                  /* why: HLT_FAILED */
    HLW_NONE,
    HLW_MEMORY,
    HLW_WIFI,                           /* no network */
    HLW_NAME,                           /* the server's name not found */
    HLW_SOCKET,                         /* the chip has no socket free */
    HLW_ID,                             /* the master refused the DMR ID */
    HLW_PASS,                           /* ... the password */
    HLW_SILENT,                         /* no answer */
    HLW_CLOSED,                         /* the master closed it, or answered no more */
};

/* @port 0: the protocol's own; @id the hotspot's (hs_core.h
 * hs_dmr_hotspot_id). HLT_RUNNING, or HLT_FAILED (hs_login_why) */
int hs_login_start(const char *host, uint16_t port, const char *pass, uint32_t id, const char *call);
/* a few times a second while it runs, and after: the goodbye goes out */
int hs_login_poll(void);
int hs_login_why(void);
void hs_login_stop(void);               /* the page closes: the socket and the memory back */

#endif

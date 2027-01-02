/* One question to a time server and its answer (udp_ntp.c), for app/qso_ntp.h:
 * a 48-byte datagram to port 123 and the first one back that is an answer to
 * it. Nothing here reads the time in it; nothing is transmitted on the air.
 *
 * Any task asks (the remote task does: qso_ntp_poll) and takes the result; the
 * Wi-Fi task, which alone calls SimpleLink, does it in udp_ntp_poll(): the name
 * looked up by the NWP's DNS client each time anew (no address is kept or
 * built in), a socket of its own for each question, on a port the NWP picks,
 * and closed after it. So a late or a second answer has nowhere to go.
 *
 * An answer is one from the address and port asked, at least 48 bytes, that
 * carries back the 8 bytes of our transmit time. Those are random (the
 * module's generator): an answer can not be made up without having seen the
 * question. Anything else is passed over and the wait goes on.
 *
 * The ticks are read next to the socket calls: @sent_ms before the datagram
 * is given to the NWP, @at_ms after the answer is out of it. What the NWP and
 * this task's other work add makes the round trip longer, so it is counted in
 * the error, never hidden. */
#ifndef UDP_NTP_H
#define UDP_NTP_H

#include <stdint.h>

#define UDP_NTP_PORT    123
#define UDP_NTP_LEN     48
#define UDP_NTP_HOST    64              /* a server's name with its end */
#define UDP_NTP_WAIT_MS 3000u           /* for the answer */

enum udp_ntp_state {
    UDP_NTP_IDLE,
    UDP_NTP_BUSY,
    UDP_NTP_ANSWER,                     /* pkt, tx, sent_ms, at_ms hold it */
    UDP_NTP_NO_NAME,                    /* the name not found */
    UDP_NTP_NO_ANSWER,
    UDP_NTP_NO_NET                      /* Wi-Fi gone meanwhile, or no socket */
};

struct udp_ntp_result {
    uint8_t pkt[UDP_NTP_LEN];
    uint8_t tx[8];                      /* the transmit time as it was sent */
    uint32_t sent_ms, at_ms;
};

/* any task: @req[0..48) to @host (a name, or an address as four numbers); its
 * transmit time is replaced by random bytes. 0, or -1 one is on its way, or
 * no name */
int udp_ntp_ask(const char *host, const uint8_t *req);
/* any task: where it is; one that is over is given once, then IDLE */
enum udp_ntp_state udp_ntp_take(struct udp_ntp_result *r);
/* any task: not wanted any more: no result comes of it */
void udp_ntp_cancel(void);

/* the Wi-Fi task */
int udp_ntp_poll(int have_ip);          /* 1 something moved: again soon */
void udp_ntp_lost(void);                /* the module stopped: its sockets are gone */

#endif

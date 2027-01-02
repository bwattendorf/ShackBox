/* A pretended Wi-Fi chip with one time server behind it, and what else
 * app/qso_ntp.c asks for (ntp_host.c): for test_qso_ntp, test_udp_ntp */
#ifndef NTP_HOST_H
#define NTP_HOST_H

#include <stdint.h>

#define NH_SERVER 0x0A010203u           /* the server's address */
#define NH_OTHER  0x0A010299u

enum nh_how {                           /* what the server does with a question */
    NH_ANSWER, NH_LOST, NH_TWICE, NH_WRONG_ORIGIN, NH_WRONG_ADDRESS, NH_WRONG_PORT, NH_SHORT,
    NH_KISS, NH_UNSYNC, NH_MODE, NH_VERSION, NH_FAR, NH_NEGATIVE
};
extern enum nh_how nh_how;
extern char nh_kiss[5];
extern int64_t nh_utc0;                 /* the true UTC, ms, at tick 0 */
extern int64_t nh_wrong;                /* ms the server is wrong */
extern uint32_t nh_there, nh_back, nh_held;     /* ms: to it, back, and how long it has it */
extern int nh_joined, nh_dns_bad, nh_no_random, nh_busy, nh_ready, nh_gone;
extern int nh_looked, nh_sent, nh_open, nh_bad_sent;
extern uint32_t nh_sent_at[64];         /* the first 64 questions' ticks */
extern uint8_t nh_last[48];
extern char nh_name[64];                /* the name looked up last */
extern int nh_saves;
void nh_reset(void);
/* a datagram of the server's own accord, @in ms from now */
void nh_deliver(uint32_t in, uint32_t from, uint16_t port, const uint8_t *b, int n);
int64_t nh_truth(void);
/* @ms go by, 5 at a time: the Wi-Fi task's turn, then the remote task's */
void nh_run(uint32_t ms);

#endif

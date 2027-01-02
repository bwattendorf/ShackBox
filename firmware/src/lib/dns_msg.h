/* A question to a DNS server and its answer (RFC 1035), as bytes: nothing
 * here connects. Used by AllStar Link's look-up of a node (app/as_link.c, SRV
 * records) and by wifi/tcp_stream.c's second way to shackbox.app's address.
 * An answer comes from the network: every length is checked, and a name's
 * pointers must go back, so that a loop ends (tests/test_dns_msg.c). */
#ifndef DNS_MSG_H
#define DNS_MSG_H

#include <stdint.h>

#define DNS_PORT 53
#define DNS_A    1
#define DNS_SRV  33
#define DNS_IN   1
#define DNS_NAME_MAX 80         /* a name's text and its end: longer ones are not ours */
#define DNS_ASK_MAX (12 + DNS_NAME_MAX + 1 + 4)     /* a question's bytes at most */
#define DNS_ANS_MAX 512         /* an answer's over UDP, as we ask */

enum { DNS_OK = 0, DNS_NONE = 1, DNS_BAD = -1 };    /* found, the server has none for us, not an answer to this question */

uint32_t dns_be16(const uint8_t *p);
/* the question for @name's records of @type into @out: its bytes, or -1 */
int dns_ask(const char *name, int type, uint16_t id, uint8_t *out, int size);
/* the name at @at of @p[0..n) into @d (may be 0), in small letters: where the next
 * field is, or -1 */
int dns_name(const uint8_t *p, int n, int at, char *d, int size);
/* a whole answer to that question: DNS_OK (*@at the first record), DNS_NONE the
 * server says that there is no such name, DNS_BAD anything else; *@rcode the
 * server's own code when it is an answer to us (it refused: not 0 or 3), else -1 */
int dns_head(const uint8_t *p, int n, const char *name, int type, uint16_t id, int *at, int *rcode);
/* an A question's answer: DNS_OK and *@ip (the first number highest), the
 * first address of @name's own that is on the Internet; DNS_NONE the server
 * answered and has none such (or refused); DNS_BAD not an answer to us */
int dns_a_read(const uint8_t *p, int n, const char *name, uint16_t id, uint32_t *ip);
/* 1 an address of the Internet: not 0, private, this device's own, link-local or a group's */
int dns_public(uint32_t ip);

#endif

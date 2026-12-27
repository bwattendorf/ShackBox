/* LOG SEND: the owner's logins at QRZ, eQSL, Club Log, HamQTH and Wavelog,
 * all in one file on the card, sealed as a certificate's key is (crates/tq8
 * seal.rs: AES-256 and an HMAC, their keys from a passphrase typed on the
 * radio by 50,000 rounds or more; the passphrase is kept nowhere).
 *
 * What the page shows without the passphrase stands before the sealed part,
 * in the clear: for which services there is a login and for which call. No
 * name, password, key or server is there. It is only believed until the file
 * is opened: then it must say what the sealed part says.
 *
 * Two files in turn (LOGINS0.SEA, LOGINS1.SEA): the new one is written, read
 * back and compared before the old one is overwritten with zeros, so a power
 * cut leaves one whole. No file named *.SEA leaves the radio over any link
 * (remote/transfer.c), and a bug report with one is refused (bug_scrub.py). */
#ifndef LOGSEND_LOGIN_H
#define LOGSEND_LOGIN_H

#include <stdint.h>
#include "logsend_queue.h"
#include "logsend_send.h"

struct ls_creds {                       /* one service's; SECRET */
    char call[17];                      /* the station call it is for; "" no login */
    char user[65];                      /* eQSL's user name, Club Log's e-mail */
    char secret[97];                    /* the password, or the owner's own key */
    char server[65];                    /* Wavelog's */
    char profile[13];                   /* Wavelog's station number */
};
struct ls_logins { struct ls_creds of[LSVC_N]; };       /* SECRET; LoTW's stays empty: it has none */

/* the fields of a login, in the order they are typed */
enum { LCF_SERVER, LCF_USER, LCF_SECRET, LCF_PROFILE, LCF_N };
/* has service @svc a field @f? */
int ls_creds_asks(int svc, int f);
/* where it is in @c, and its size with its end */
char *ls_creds_field(struct ls_creds *c, int f, int *size);
/* the first field of @c that is missing or can not be right, or -1: none */
int ls_creds_wrong(int svc, const struct ls_creds *c);
/* @c for ls_req_build(); the texts stay @c's */
void ls_creds_login(int svc, const struct ls_creds *c, const char *prog_key, struct ls_login *out);

/* the file's part in the clear */
struct ls_logins_head { uint32_t seq; char call[LSVC_N][17]; };        /* "" no login */
/* 1 if the open file says what its head said */
int ls_logins_true(const struct ls_logins *l, const struct ls_logins_head *h);

#define LS_LOGINS_FILE_MAX 2048
#define LS_LOGINS_PLAIN ((int)sizeof(struct ls_logins))
/* the head of @file (@n bytes), and where its sealed part begins: that
 * place, or 0: it is no such file, or damaged */
int ls_logins_read(const uint8_t *file, uint32_t n, struct ls_logins_head *h);
/* the head for @l, numbered @seq, onto @file: its length (LS_LOGINS_HEAD) */
#define LS_LOGINS_HEAD 112
int ls_logins_head(const struct ls_logins *l, uint32_t seq, uint8_t *file);
/* once the sealed part (to byte @n) is after it: the sum over all of it */
void ls_logins_sum(uint8_t *file, uint32_t n);

/* The card's task. The newest whole one of the two into @file
 * (LS_LOGINS_FILE_MAX bytes, 4-byte aligned): 0 and *@n; 1 there is none; -1
 * the card */
int ls_logins_load(uint8_t *file, uint32_t *n, struct ls_logins_head *h);
/* @file as the new one, and the old one gone: 0; -1 not saved, the old one
 * as it was; 1 saved, but the old one could not be erased */
int ls_logins_save(const uint8_t *file, uint32_t n);
/* both overwritten with zeros and deleted: 0, or -1 */
int ls_logins_forget(void);

#endif

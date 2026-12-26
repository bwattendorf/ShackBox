/* The certificate page of LOG SEND (docs/LOGGING_DESIGN.md B5.1): a small
 * web server of the app's own, for one page and one file. ShackBox's
 * (web.c) does not run while a card app does, and this one is no part of
 * ShackBox: an app that links it serves this and nothing else.
 *
 *   GET  /cert       the page (cert_page.html), which checks in the browser
 *                    that the file is a .p12 with a password; "/" the same
 *   POST /login      the console password in the body: a session cookie, as
 *                    web.c's
 *   POST /cert/p12   the file, 16 kB at most, into RAM (app/cert_recv.h);
 *                    never on the card, never logged. 204 taken, 409 no
 *                    file waited for or one there already, 413 too large
 *
 * It listens only while the operator has the WAITING screen open, 5 minutes
 * at most (and some seconds after, to answer), and only on a network with a
 * password, with CONSOLE=ON and a console password in WIFI.TXT. Every
 * request's Host must be the radio (web_guard.h), and what posts must come
 * from the radio's own page. The certificate's password is never asked for
 * here: it is typed on the radio. */
#ifndef CERT_WEB_H
#define CERT_WEB_H

#include <stdint.h>

enum cert_web_why {                     /* why the page can not be used now */
    CERT_WEB_READY,
    CERT_WEB_WLAN_OFF,
    CERT_WEB_NOT_JOINED,
    CERT_WEB_OPEN_NET,                  /* a network without a password: all of it could be heard */
    CERT_WEB_NO_PASS,                   /* CONSOLE=OFF, or no CONSOLE_PASSWORD */
    CERT_WEB_ABSENT                     /* this build has no such page (apps/logsend/logsend_noweb.c) */
};

/* the gui task */
enum cert_web_why cert_web_why(void);
void cert_web_open(void);               /* the operator waits for a file: 5 minutes from now */
void cert_web_close(void);              /* he does not any more: what came is wiped */
uint32_t cert_web_secs(void);           /* left of the 5 minutes, 0 over (or a file came) */
int cert_web_up(void);                  /* 1 once it listens */
uint32_t cert_web_ip(void);             /* our address, host order; 0 none */
/* 1 if a file came: its size, and the sender's address (host order) */
int cert_web_held(uint32_t *len, uint32_t *ip);
/* the file into @out, and wiped here: its size, 0 none or over @size */
uint32_t cert_web_take(uint8_t *out, uint32_t size);

#if SIM
void cert_web_sim(int file);            /* the simulator's: the network is there; @file 1: one came */
#endif

#endif

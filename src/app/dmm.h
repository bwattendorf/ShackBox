/* MENU > DIGITAL > DMM's work (dmm.c): a Bluetooth multimeter read
 * through a bridge on the network (dmm_line.h), polled, its figures,
 * its alarm and its log. Receive only: nothing is sent on the air.
 *
 * The remote task, the card's owner, does it all in dmm_poll(): it asks
 * the bridge ("R\n") through the TCP client (tcp_client.h, shared with
 * HOME) every DMM_POLL_MS, while the page is open, or the log or the
 * alarm is on, and not otherwise; reads \SHACKBOX\CONFIG\DMM.TXT for the
 * bridge's address; and appends the log's rows to \SHACKBOX\LOGS\DMM\. Its
 * state (the readings, the trend, the log's buffer) is on the heap only
 * while it polls. The gui task asks (the dmm_set_* calls) and reads
 * (dmm_get, dmm_trend); the alarm and the log are off after a restart. */
#ifndef DMM_H
#define DMM_H

#include <stdint.h>
#include "dmm_line.h"
#include "dmm_stat.h"

#define DMM_LOG_EVERY_MS 1000           /* a log row a second at most */
#define DMM_FLUSH_MS     10000          /* the rows to the card that often */

struct dmm_status {
    int on;                             /* polling: the state is there */
    int no_mem;                         /* refused by heap_room */
    uint32_t seq;                       /* counts the changes */
    int wifi;                           /* the radio has an address */
    int have;                           /* @r holds an answer */
    uint32_t age_ms;                    /* since it came */
    struct dmm_reading r;
    char err[40];                       /* the last exchange's failure, "" none */
    uint32_t polls, answers, failures;
    char host[DMM_HOST_MAX + 1];
    uint16_t port;
    int cfg;                            /* DMM.TXT: 0 not read yet, 1 read, -1 none (defaults) */
    int cfg_bad;                        /* its lines skipped */
    struct dmm_stats st;
    struct dmm_alarm al;
    uint32_t alarm_events;              /* counts the alarm's rings */
    char alarm_text[2][48];             /* the last ring's two lines */
    int log_on;
    char log_name[13];                  /* the file the rows go to */
    uint32_t log_rows;                  /* written to the card */
    uint32_t log_waiting;               /* in the buffer */
    char log_note[48];                  /* a failure, "" none */
};

/* the gui task */
void dmm_page(int open);                /* the page opened or closed */
void dmm_get(struct dmm_status *s);
/* the trend's points (oldest first) into @out (@max), their family into
 * *@fam: their count */
int dmm_trend(int64_t *out, int max, int *fam);
void dmm_set_log(int on);
void dmm_reset(void);                   /* min/max/mean from now */
void dmm_reload(void);                  /* DMM.TXT read again */
/* the alarm: on or off; a limit (@hi 1 the high one) set (@have) to
 * @nano of family @fam, which the other limit takes too */
void dmm_set_alarm(int on);
void dmm_set_limit(int hi, int have, int64_t nano, int fam);
/* the alarm's rings: their count, and the last one's lines into @a, @b
 * (48 bytes each) */
uint32_t dmm_alarm_rings(char *a, char *b);

/* the remote task */
void dmm_poll(void);

#endif

/* UTC for what must be on time (ontime.c): FT8's, JS8's and WSPR's slots,
 * the satellites' passes, POTA's day. The one rule, here and nowhere else:
 *
 *   ONTIME_GPS   the GPS's, while it is current (its last RMC ONTIME_GPS_MS
 *                old at most, as timeset_ok and ft8_utc_ms had it)
 *   ONTIME_NET   else the network's (app/qso_ntp.h: SET > Time Set > NTP
 *                Function, OFF until the owner turns it on and chooses a
 *                server), carried on by the tick, while it is ONTIME_PC_MS
 *                old at most and was right to ONTIME_SLOT_ERR_MS at its start
 *   ONTIME_PC    else the PC's, given over the USB cable (the console's
 *                "time", tools/ic705_update.py --time) and carried on by
 *                the tick, while it is ONTIME_PC_MS old at most
 *   ONTIME_NONE  else none: the pages wait and say so, no slot is keyed
 *
 * The GPS always wins, from the moment it has a time; then the network before
 * the PC (the owner's order, 2027-01-02). Never the clock chip, never the
 * GPS's earlier time run on (utc_clock.h's UTC_CHIP, UTC_HELD: right to
 * seconds, not to a slot). So without a PC's or a network's time everything
 * here is as it was with the GPS alone.
 *
 * THE NETWORK'S TIME. What a server answered, with the error it can have:
 * half the round trip, the server's own distance from its reference, and the
 * ticks' step. Over ONTIME_SLOT_ERR_MS (the PC's own limit) it is for the
 * clocks and the logbook only, and the slots fall through to the PC's, if
 * that one is good. NTP is not authenticated: who can change the network's
 * traffic can give a wrong time, so what must be safe against that asks the
 * GPS alone (utc_clock.h). A new answer takes the old one's place only when
 * it is at least as good (ontime_net_put), and one answer serves for 2 hours
 * with one asked for each hour: so the source does not change to and fro
 * between two answers. Nothing here or in the senders moves a slot that is
 * being sent: a transmission is keyed once, by the time at its start, and
 * then runs by its own samples. When the network's and the PC's time are
 * further apart than both their errors, that is logged once and shown
 * (ontime_apart); the order stays.
 *
 * THE PC'S TIME comes over the USB console and no other way: on the network
 * console and the web page "time set", "use" and "clear" are refused, as
 * anyone on the network could move the slots. In two steps, so that it is
 * never used before its error is known: "time set DATE TIME" is only held;
 * "time use MS", with the round trip the PC measured for that "set", puts
 * it to use with half the round trip added (the radio took the line that
 * much after the PC read its clock, give or take that half). A round trip
 * over ONTIME_RT_MAX_MS is refused: right to 0.2 s or not at all. A time
 * from before this firmware was built is refused too (the PC's clock is
 * not set). The PC's own clock is believed as it is: it must be set from
 * the Internet.
 *
 * Both are kept in RAM by the program they were given to. Starting a card app and
 * leaving one take them along with their age (ontime_pass.c, #278); a power-off,
 * a restart and a crash lose them (send the PC's again; a card app takes it too
 * while it runs, the console is the same. A card app does not ask the network).
 *
 * HOW LONG. The tick counts the CPU's crystal (rtos/tick.c), taken here as
 * ONTIME_PPM off at worst: not measured on a radio. That is 0.36 s an hour;
 * FT8 wants about 1 s: 0.2 s at the start and 2 hours' drift (0.72 s) make
 * 0.92 s. So the slots run on the PC's time for ONTIME_PC_MS, 2 hours; then
 * they stop as with no time at all and the page says the PC's time is too
 * old. The clocks and the logbook (utc_clock.h's UTC_PC: seconds will do)
 * keep it for ONTIME_KEEP_MS, 12 hours, as the GPS's earlier time; then it
 * is forgotten (ontime_poll: before the tick's count could come round and
 * make it young again).
 *
 * Nothing here keys, tunes or refuses a transmission: it says WHEN a slot
 * is, never whether it may be sent (tx_guard.h, gen_tx.h as they were).
 * Safe from any task. */
#ifndef ONTIME_H
#define ONTIME_H

#include <stdint.h>

#define ONTIME_GPS_MS    3000u          /* as TIMESET_STALE_MS */
#define ONTIME_RT_MAX_MS 400u           /* the PC's round trip at most: half of it is the error */
#define ONTIME_STEP_MS   2u             /* the tick's own ms and the PC's, on top of that half */
#define ONTIME_HELD_MS   5000u          /* "time use" follows "time set" within this, or the held one is dropped */
#define ONTIME_PPM       100u           /* the tick's crystal, at worst (assumed) */
#define ONTIME_PC_MS     (2u * 60u * 60u * 1000u)
#define ONTIME_KEEP_MS   (12u * 60u * 60u * 1000u)  /* as UTC_HOLD_MS */
#define ONTIME_NET_MS    (6u * 60u * 60u * 1000u)   /* the network's is fresh for the clocks and the logbook: before any PC's */
#define ONTIME_SLOT_ERR_MS (ONTIME_RT_MAX_MS / 2 + ONTIME_STEP_MS)  /* at its start, for the slots: PC or network */
#define ONTIME_AHEAD_S   (20u * 366u * 86400u)      /* a network's time so long after the firmware's build is not one */
#define ONTIME_WORST_MS  1000u          /* what a slot bears (FT8: about 1 s) */
/* how far the tick may have drifted in @age_ms (to 49 days), ms */
#define ONTIME_DRIFT_MS(age_ms) ((age_ms) / 1000u * ONTIME_PPM / 1000u)

_Static_assert(ONTIME_SLOT_ERR_MS + ONTIME_DRIFT_MS(ONTIME_PC_MS) <= ONTIME_WORST_MS,
               "the PC's or the network's time is right enough for a slot for as long as the slots run on it");
_Static_assert(ONTIME_PC_MS <= ONTIME_KEEP_MS, "not for the slots longer than it is kept");

enum ontime_src { ONTIME_NONE, ONTIME_PC, ONTIME_NET, ONTIME_GPS };

struct ontime {
    enum ontime_src src;
    int32_t day_ms;                     /* UTC ms of the day; -1 none */
    int64_t unix_ms;                    /* UTC ms since 1970; 0 none, and the GPS's when its date is not one */
    uint32_t age_s;                     /* ONTIME_PC, ONTIME_NET: since it was given */
    uint32_t err_ms;                    /* ONTIME_PC, ONTIME_NET: how far off it may be now (the start's and the drift's) */
    uint8_t pc_old;                     /* ONTIME_NONE: the PC gave a time, too old for this by now */
};

/* any task: the time now by the rule; its src */
enum ontime_src ontime_get(struct ontime *o);
/* UTC ms of the day for the slots (FT8, FT4, JT65, WSPR, Scout, JS8); -1 none */
int32_t ontime_day_ms(void);
/* UTC ms since 1970 (the satellites' passes); -1 none */
int64_t ontime_unix_ms(void);
/* UTC as Unix seconds (POTA's day and its contacts); 0 none */
uint32_t ontime_unix(void);
/* the PC's time for the clocks (utc_clock.h), ONTIME_KEEP_MS old at most:
 * 1 with *@unix_s and *@age_s; 0 none */
int ontime_pc(uint32_t *unix_s, uint32_t *age_s);
/* the network's for the logbook (qso_ntp.h), ONTIME_NET_MS old at most: as ontime_pc */
int ontime_net(uint32_t *unix_s, uint32_t *age_s);
/* the clocks' (utc_clock.h): the network's while it is fresh, else the
 * younger of the two: ONTIME_NET or ONTIME_PC with *@unix_s and *@age_s;
 * ONTIME_NONE */
enum ontime_src ontime_clock(uint32_t *unix_s, uint32_t *age_s);
/* a server's answer (app/qso_ntp.c): UTC @unix_ms at tick @at_ms, @err_ms off
 * at most. ONTIME_OK; ONTIME_EARLY: a date before the firmware's build, or 20
 * years after it: not taken; ONTIME_KEPT: the one there is better, and stays */
int ontime_net_give(int64_t unix_ms, uint32_t err_ms, uint32_t at_ms);
void ontime_net_clear(void);            /* NTP turned OFF, another server: its time goes */
/* the network's time is now good for the slots: 1 */
int ontime_net_slots(void);
/* both are kept and further apart than their errors together: 1, and into
 * *@ms the network's minus the PC's */
int ontime_apart(int32_t *ms);
/* the remote task, every round: both forgotten once ONTIME_KEEP_MS old,
 * whoever asks or not; ontime_apart's W line, once */
void ontime_poll(void);
/* A card app started or left (rtos/ontime_pass.c): the time goes along with
 * its age, so its 2 and 12 hours count from when the PC gave it.
 * ontime_pass_on: the last thing of the program that goes, interrupts off
 * (remote/restart.c). ontime_arrive: once in the next one's remote task;
 * 1: a time came, 0: none. @to: which program it is meant for, and is */
enum { ONTIME_TO_APP = 1, ONTIME_TO_SHACKBOX };
void ontime_pass_on(int to);
int ontime_arrive(int to);
/* the console's "time [set DATE TIME|use MS|clear]" (rtos/remote_task.c) */
int ontime_cmd(int argc, char **argv);

/* ------------------------------------------- the rule, for the host tests */

struct ontime_pc {                      /* the PC's time, in RAM; the network's too (never held) */
    uint8_t have;                       /* in use: unix_ms was UTC at tick at_ms, err_ms off at most */
    uint8_t held;                       /* "time set" came: held_unix_ms at tick held_at_ms, not used */
    uint16_t err_ms;
    uint32_t at_ms, held_at_ms;
    int64_t unix_ms, held_unix_ms;
};

struct ontime_gps {                     /* the GPS's clock, a steady copy (drivers/gps.h) */
    int ok;                             /* on, and the time is the receiver's */
    int year, month, day, hh, mm, ss;
    uint32_t at_ms;                     /* when its last RMC came, task ms */
};

enum { ONTIME_OK, ONTIME_BAD, ONTIME_EARLY, ONTIME_NOT_HELD, ONTIME_SLOW, ONTIME_KEPT };

/* "2027-01-01" and "12:34:56" or "12:34:56.789" (1 to 3 digits of the
 * second) as UTC ms since 1970 (2000..2099): 0, or -1 not a date and time */
int ontime_parse(const char *date, const char *time, int64_t *unix_ms);
/* "time set": @unix_ms held at @now_ms, what is in use left as it is.
 * ONTIME_OK, or ONTIME_EARLY (before @oldest_ms: nothing held) */
int ontime_pc_hold(struct ontime_pc *p, int64_t unix_ms, int64_t oldest_ms, uint32_t now_ms);
/* "time use": the held one in use, @rt_ms the PC's round trip. ONTIME_OK,
 * ONTIME_NOT_HELD (none, or held over ONTIME_HELD_MS ago) or ONTIME_SLOW
 * (over ONTIME_RT_MAX_MS); not OK: what was in use stays, the held one goes */
int ontime_pc_use(struct ontime_pc *p, uint32_t rt_ms, uint32_t now_ms);
/* the PC's time in use, as it is kept, for the next program (interrupts
 * off): 0 none; and the one the last program had, unless one is here: 1 taken */
int ontime_pc_peek(struct ontime_pc *p);
int ontime_pc_put(const struct ontime_pc *p);
int ontime_net_peek(struct ontime_pc *n);               /* the network's, the same two */
int ontime_net_arrived(const struct ontime_pc *n);
/* the PC's time at @now_ms if it is @limit_ms old at most: 1 with
 * *@unix_ms and *@age_ms; 0 none. One ONTIME_KEEP_MS old is forgotten */
int ontime_pc_now(struct ontime_pc *p, uint32_t limit_ms, uint32_t now_ms, int64_t *unix_ms, uint32_t *age_ms);
/* @n good for the slots at @now_ms: 1 */
int ontime_net_good(struct ontime_pc *n, uint32_t now_ms);
/* @new in the place of @n, if it is at least as good at @now_ms: ONTIME_OK,
 * ONTIME_KEPT */
int ontime_net_put(struct ontime_pc *n, const struct ontime_pc *new, uint32_t now_ms);
/* ontime_apart's */
int ontime_apart_of(struct ontime_pc *n, struct ontime_pc *p, uint32_t now_ms, int32_t *ms);
/* the rule at @now_ms: @n the network's, @p the PC's */
enum ontime_src ontime_rule(const struct ontime_gps *g, struct ontime_pc *n, struct ontime_pc *p, uint32_t now_ms,
                            struct ontime *o);

#endif

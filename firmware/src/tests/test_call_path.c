/* How a digital voice call was heard (app/call_path.c), the one rule the RX
 * HISTORY's needed mark and its LOG key share: as it was when the call came,
 * wherever the radio is now; D-STAR's own header; and the network's calls
 * told from the receiver's (drivers/call_rx.c). Calls made up. */
#include "host.h"
#define __asm__                         /* one core, one thread here: no barrier */
#define volatile(...) ((void)0)
#include "../drivers/call_rx.c"
#undef volatile
#undef __asm__
#include "call_path.h"
#include "qso_entry_logic.h"

static struct call_entry entry(int mode, const char *rpt1, const char *rpt2)
{
    struct call_entry e;

    memset(&e, 0, sizeof e);
    e.mode = (uint8_t)mode;
    e.flags = CALL_GROUP | CALL_CRYPT;
    strcpy(e.text[CALL_T_RPT1], rpt1);
    strcpy(e.text[CALL_T_RPT2], rpt2);
    return e;
}

/* heard with the shift @s and the network @n; asked when the radio has the
 * other shift */
static int heard(int mode, const char *rpt1, const char *rpt2, int s, int n)
{
    struct call_entry e = entry(mode, rpt1, rpt2);

    call_path_keep(&e, s, n);
    CHECK_EQ(e.flags & 7, CALL_GROUP | CALL_CRYPT);
    CHECK_EQ(call_path_of(&e, 0), call_path_of(&e, 1));
    return call_path_of(&e, !s);
}

/* the radio's mode changed in the middle of a call: over at that moment,
 * kept with its own mode, and no call of the new one; a network's goes on */
static void test_left(void)
{
    static const uint8_t dmr = CALL_DMR, ysf = CALL_YSF;
    struct call c;

    while (call_rx_ended(&c))
        ;
    call_rx_poll(100000);               /* whatever was on: over */
    while (call_rx_ended(&c))
        ;
    CHECK_EQ(call_rx_active(), 0);
    call_rx_left();                     /* no call: nothing */
    call_rx_poll(100010);
    CHECK_EQ(call_rx_ended(&c), 0);

    call_rx_post(CI_ALIVE, &dmr, 1);
    call_rx_left();                     /* said before the poll took the first word */
    call_rx_poll(100100);
    CHECK_EQ(call_rx_active(), 0);
    CHECK_EQ(call_rx_ended(&c), 1);
    CHECK_EQ(c.mode, CALL_DMR);
    CHECK_EQ(c.last_ms, 100100u);
    CHECK_EQ(call_rx_ended(&c), 0);

    call_rx_post(CI_ALIVE | CALL_POST_NET, &ysf, 1);
    call_rx_poll(100200);
    call_rx_left();
    call_rx_poll(100300);
    CHECK_EQ(call_rx_active(), 1);
    call_rx_poll(110000);
}

/* Busy Lockout's question (radio.c, #308): is a call on the AIR? A network's
 * on the display is none, and does not hide one either */
static void test_on_air(void)
{
    static const uint8_t dstar = CALL_DSTAR;

    call_rx_poll(200000);
    CHECK_EQ(call_rx_on_air(), 0);
    call_rx_post(CI_ALIVE | CALL_POST_NET, &dstar, 1);
    call_rx_poll(200100);
    CHECK_EQ(call_rx_active(), 1);      /* on the display */
    CHECK_EQ(call_rx_on_air(), 0);      /* the hotspot may relay it */
    call_rx_post(CI_ALIVE, &dstar, 1);  /* and somebody keys up */
    call_rx_post(CI_ALIVE | CALL_POST_NET, &dstar, 1);
    call_rx_poll(200200);
    CHECK_EQ(call_rx_on_air(), 1);
    call_rx_post(CI_END | CALL_POST_NET, &dstar, 1);
    call_rx_poll(200300);
    CHECK_EQ(call_rx_on_air(), 1);      /* the network's end is not his */
    call_rx_post(CI_END, &dstar, 1);
    call_rx_poll(200400);
    CHECK_EQ(call_rx_on_air(), 0);
    call_rx_post(CI_ALIVE, &dstar, 1);
    call_rx_poll(200500);
    CHECK_EQ(call_rx_on_air(), 1);
    call_rx_poll(210000);               /* lost, no end heard */
    CHECK_EQ(call_rx_on_air(), 0);
}

int main(void)
{
    struct call_entry e;
    struct call c;
    uint8_t m = CALL_DSTAR, ids[10] = { CALL_DMR, CALL_GROUP, 0, 0, 1, 0, 0, 2, 1, 1 };

    CHECK_EQ(heard(CALL_DMR, "", "", 0, 0), QSO_PATH_DIRECT);
    CHECK_EQ(heard(CALL_DMR, "", "", 1, 0), QSO_PATH_RPT);
    CHECK_EQ(heard(CALL_YSF, "", "", 0, 1), QSO_PATH_INET);
    CHECK_EQ(heard(CALL_YSF, "", "", 1, 1), QSO_PATH_INET);
    /* D-STAR says it itself */
    CHECK_EQ(heard(CALL_DSTAR, "N0CALL B", "N0CALL G", 0, 0), QSO_PATH_RPT);
    CHECK_EQ(heard(CALL_DSTAR, "", "N0CALL B", 0, 0), QSO_PATH_RPT);
    CHECK_EQ(heard(CALL_DSTAR, "DIRECT", "DIRECT", 1, 0), QSO_PATH_DIRECT);
    CHECK_EQ(heard(CALL_DSTAR, "DIRECT  ", "DIRECT  ", 0, 0), QSO_PATH_DIRECT);
    CHECK_EQ(heard(CALL_DSTAR, "", "        ", 1, 0), QSO_PATH_RPT);        /* not said: the shift */
    CHECK_EQ(heard(CALL_DSTAR, "********", "********", 0, 0), QSO_PATH_DIRECT);
    CHECK_EQ(heard(CALL_DSTAR, "DIRECT", "DIRECT", 0, 1), QSO_PATH_INET);
    CHECK_EQ(heard(CALL_DSTAR, "N0CALL B", "N0CALL G", 0, 1), QSO_PATH_INET);

    /* an entry from a file that kept nothing: the header, else the shift now */
    e = entry(CALL_DSTAR, "N0CALL B", "N0CALL G");
    CHECK_EQ(call_path_of(&e, 0), QSO_PATH_RPT);
    e = entry(CALL_DMR, "", "");
    CHECK_EQ(call_path_of(&e, 0), QSO_PATH_DIRECT);
    CHECK_EQ(call_path_of(&e, 1), QSO_PATH_RPT);
    CHECK_EQ((int)sizeof(struct call_entry), 232);  /* the file's */

    /* a call the hotspot's network posts, then one off the air */
    call_rx_post(CI_ALIVE | CALL_POST_NET, &m, 1);
    call_rx_poll(1000);
    CHECK(call_rx_get(&c) && c.active && c.net);
    CHECK_EQ(c.mode, CALL_DSTAR);
    call_rx_post(CI_END | CALL_POST_NET, &m, 1);
    call_rx_poll(1100);
    CHECK(call_rx_ended(&c) && c.net);
    call_rx_post(CI_ALIVE, &m, 1);
    call_rx_post(CI_END, &m, 1);
    call_rx_poll(1200);
    CHECK(call_rx_ended(&c) && !c.net);
    call_rx_post(CI_IDS | CALL_POST_NET, ids, 10);
    call_rx_poll(1300);
    CHECK(call_rx_get(&c) && c.net && c.src == 1 && c.dst == 2 && c.flags == CALL_GROUP);
    test_left();
    test_on_air();
    return check_done("test_call_path");
}

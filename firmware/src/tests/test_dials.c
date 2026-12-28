/* dials.c: the encoders' Gray code, the main dial's counter */
#include "host.h"
#include "../drivers/dials.c"

/* A on the low bit, B on the next: the levels of one encoder's pins */
static void levels(int d, unsigned ab)
{
    unsigned keep = PPR(8) & ~(3u << pin_a[d - DIAL_PBT]);

    PPR(8) = keep | ab << pin_a[d - DIAL_PBT];
    dials_sample();
}

/* through @states (2 bits each) from 00 */
static void turn(int d, const unsigned *states, int n)
{
    for (int i = 0; i < n; i++)
        levels(d, states[i]);
}

/* the knob let alone for a while */
static void rest(void)
{
    for (int i = 0; i < 25; i++)
        dials_sample();
}

int main(void)
{
    static const unsigned cw[] = { 1, 3, 2, 0 };        /* A leads: clockwise */
    static const unsigned ccw[] = { 2, 3, 1, 0 };
    static const unsigned bounce[] = { 1, 0, 1, 0 };
    static const unsigned skip[] = { 3, 0 };            /* two lines at once, there and back: no step */

    PPR(8) = 0;
    dials_start();
    for (int d = DIAL_PBT; d <= DIAL_MULTI; d++) {
        turn(d, cw, 4);
        CHECK_EQ(dials_take(d), 4);
        turn(d, cw, 4);
        turn(d, cw, 4);
        CHECK_EQ(dials_take(d), 8);
        turn(d, ccw, 4);
        CHECK_EQ(dials_take(d), -4);
        turn(d, bounce, 4);
        CHECK_EQ(dials_take(d), 0);
        rest();
        turn(d, skip, 2);
        CHECK_EQ(dials_take(d), 0);
        CHECK_EQ(dials_take(d), 0);
        /* the snap into a click: two steps in one sample, none lost */
        for (int k = 0; k < 10; k++) {
            static const unsigned late[] = { 1, 2, 0 }, end[] = { 1, 3, 0 }, first[] = { 3, 2, 0 };

            rest();
            turn(d, k % 3 == 0 ? late : k % 3 == 1 ? end : first, 3);
        }
        CHECK_EQ(dials_take(d), 40);
        for (int k = 0; k < 10; k++) {
            static const unsigned late[] = { 2, 1, 0 }, end[] = { 2, 3, 0 }, first[] = { 3, 1, 0 };

            rest();
            turn(d, k % 3 == 0 ? late : k % 3 == 1 ? end : first, 3);
        }
        CHECK_EQ(dials_take(d), -40);
        /* a bounce first, then the snap: never the wrong way */
        rest();
        turn(d, (const unsigned[]){ 1, 0, 3, 2, 0 }, 5);
        CHECK_EQ(dials_take(d), 4);
        /* a jump with nothing near it: which way is not known, not counted */
        rest();
        levels(d, 3);
        rest();
        turn(d, (const unsigned[]){ 2, 0 }, 2);
        CHECK_EQ(dials_take(d), 2);
    }

    /* the encoders apart: one turning leaves the others */
    turn(DIAL_AF, cw, 4);
    CHECK_EQ(dials_take(DIAL_PBT), 0);
    CHECK_EQ(dials_take(DIAL_AF), 4);
    CHECK_EQ(dials_take(DIAL_MULTI), 0);

    /* the main dial: MTU2's 16-bit count, across its wrap */
    CHECK_EQ(MTU2_TMDR_1, 0x04);                        /* phase counting mode 1 */
    CHECK_EQ(dials_take(DIAL_MAIN), 0);
    MTU2_TCNT_1 = 5;
    CHECK_EQ(dials_take(DIAL_MAIN), 5);
    MTU2_TCNT_1 = 65533;
    CHECK_EQ(dials_take(DIAL_MAIN), -8);
    MTU2_TCNT_1 = 2;
    CHECK_EQ(dials_take(DIAL_MAIN), 5);
    CHECK_STR(dial_name(DIAL_MULTI), "MULTI");
    CHECK_STR(dial_name(DIAL_COUNT), "?");
    return check_done("test_dials");
}

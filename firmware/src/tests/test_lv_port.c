/* Whose touch LVGL is handling (gui/lv_port.c lv_port_hand, #included):
 * CODE PLUG's UNLOCK takes only one made by a hand on the panel, never one
 * from the console, the web page or the network ("ui touch"), nor one that
 * was partly so. The queue as LVGL reads it, a state a read. */
#include <stdio.h>
#include "host.h"
#include "../gui/lv_port.c"

/* only what read_pointer and lv_port_touch need is linked (gc-sections) */

/* LVGL's turn: the queue read to its end; the last state */
static lv_indev_data_t turn(void)
{
    lv_indev_data_t d;

    memset(&d, 0, sizeof d);
    do {
        read_pointer(0, &d);
    } while (d.continue_reading);
    return d;
}

/* a touch, down by @down's kind and up by @up's: is it a hand's when LVGL
 * sees it end (a click)? */
static int click(int down, int up)
{
    lv_port_touch(1, 10, 10, down);
    turn();
    lv_port_touch(0, 10, 10, up);
    turn();
    return lv_port_hand();
}

int main(void)
{
    lv_indev_data_t d;

    CHECK_EQ(lv_port_hand(), 0);                /* none yet */
    CHECK_EQ(click(1, 1), 1);
    CHECK_EQ(click(0, 0), 0);                   /* "ui touch", the web page */
    CHECK_EQ(click(0, 1), 0);                   /* pressed by the console, let go by a hand */
    CHECK_EQ(click(1, 0), 0);
    CHECK_EQ(click(1, 1), 1);                   /* the next one whole: a hand's again */
    /* a finger held elsewhere, the console moves the point onto the key */
    lv_port_touch(1, 10, 10, 1);
    turn();
    CHECK_EQ(lv_port_hand(), 1);
    lv_port_touch(1, 200, 100, 0);
    d = turn();
    CHECK_EQ(d.point.x, 200);
    CHECK_EQ(lv_port_hand(), 0);
    lv_port_touch(1, 200, 100, 1);
    turn();
    CHECK_EQ(lv_port_hand(), 0);                /* until let go */
    lv_port_touch(0, 200, 100, 1);
    turn();
    CHECK_EQ(lv_port_hand(), 0);
    /* a move over one still queued takes its place, not its hand */
    lv_port_touch(1, 10, 10, 0);
    lv_port_touch(1, 11, 11, 1);
    turn();
    CHECK_EQ(lv_port_hand(), 0);
    lv_port_touch(0, 11, 11, 1);
    turn();
    lv_port_touch(1, 10, 10, 1);
    lv_port_touch(1, 11, 11, 0);
    turn();
    CHECK_EQ(lv_port_hand(), 0);
    lv_port_touch(0, 11, 11, 1);
    turn();
    /* a whole tap in one turn; and the queue full */
    lv_port_touch(1, 5, 5, 1);
    lv_port_touch(0, 5, 5, 1);
    turn();
    CHECK_EQ(lv_port_hand(), 1);
    for (int i = 0; i < TOUCH_QUEUE; i++)
        lv_port_touch(!(i & 1), 5, 5, i != TOUCH_QUEUE - 1);
    lv_port_touch(1, 5, 5, 1);                  /* takes the last one's place, not a hand's */
    turn();
    CHECK_EQ(lv_port_hand(), 0);
    return check_done("test_lv_port");
}

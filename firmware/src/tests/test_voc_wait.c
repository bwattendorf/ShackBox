/* test_voc_wait: which voc task job answers which console command
 * (app/voc_wait.c): a job ending after its command gave up answers no
 * later command, and its result block is the voc task's to free */
#include "host.h"
#include "lib.h"
#include "voc_wait.h"

int main(void)
{
    struct voc_wait w = { 0, 0, 0 };
    uint8_t a, b;

    /* a job waited for and ended: the command's */
    a = voc_wait_begin(&w);
    CHECK(a != 0);
    CHECK_EQ(voc_wait_got(&w, a), 0);
    CHECK_EQ(voc_wait_done(&w, a), 1);
    CHECK_EQ(voc_wait_got(&w, a), 1);
    /* a command gives up; its job ends late: not the next command's answer */
    a = voc_wait_begin(&w);
    CHECK_EQ(voc_wait_give_up(&w, a), 0);
    b = voc_wait_begin(&w);
    CHECK(b != a);
    CHECK_EQ(voc_wait_done(&w, a), 0);  /* the late one: its block the voc task's to free */
    CHECK_EQ(voc_wait_got(&w, b), 0);   /* a notify now would find nothing of its own */
    CHECK_EQ(voc_wait_done(&w, b), 1);
    CHECK_EQ(voc_wait_got(&w, b), 1);
    /* the late one ends while the next command waits: still not its answer */
    a = voc_wait_begin(&w);
    voc_wait_give_up(&w, a);
    b = voc_wait_begin(&w);
    CHECK_EQ(voc_wait_done(&w, a), 0);
    CHECK_EQ(voc_wait_got(&w, b), 0);
    CHECK_EQ(voc_wait_give_up(&w, b), 0);
    CHECK_EQ(voc_wait_done(&w, b), 0);  /* and b, given up, is the voc task's too */
    /* ended at the last moment, before the give-up: the command's */
    a = voc_wait_begin(&w);
    CHECK_EQ(voc_wait_done(&w, a), 1);
    CHECK_EQ(voc_wait_give_up(&w, a), 1);
    /* the numbers wrap past 0 */
    for (int i = 0; i < 300; i++) {
        a = voc_wait_begin(&w);
        CHECK(a != 0);
    }
    CHECK_EQ(voc_wait_done(&w, 0), 0);
    CHECK_EQ(voc_wait_got(&w, 0), 0);
    /* the wait: 10 s, and each frame's pass 40 ms */
    CHECK_EQ(voc_wait_secs(250, 2), 30);
    CHECK_EQ(voc_wait_secs(3000, 2), 250);
    CHECK_EQ(voc_wait_secs(250, 12 * 3), 370);
    CHECK_EQ(voc_wait_secs(0, 2), 10);
    CHECK_EQ(voc_wait_secs(-5, 2), 10);
    CHECK_EQ(voc_wait_secs(1000000, 1000), 3610);
    return check_done("test_voc_wait");
}

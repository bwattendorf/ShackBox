/* app/vfo_ab.c: A/B there and back leaves both as they were, each with its
 * own mode; A=B; bad saved bytes read as "not set" */
#include "host.h"
#include "../app/vfo_ab.c"

static int can(uint32_t hz, int mode)
{
    return hz <= 470000000u && mode < 13;
}

int main(void)
{
    struct vfo_ab v = { 0, 0, 0 };
    uint32_t hz = 14074000;
    int mode = 1;

    vfo_ab_swap(&v, &hz, &mode);        /* never set: B begins as a copy of A */
    CHECK_EQ(v.on_b, 1);
    CHECK_EQ(hz, 14074000u);
    CHECK_EQ(mode, 1);
    hz = 146520000, mode = 5;           /* B tuned elsewhere */
    vfo_ab_swap(&v, &hz, &mode);
    CHECK_EQ(v.on_b, 0);
    CHECK_EQ(hz, 14074000u);
    CHECK_EQ(mode, 1);
    CHECK_EQ(v.hz, 146520000u);
    CHECK_EQ(v.mode, 5);
    for (int i = 0; i < 4; i++)
        vfo_ab_swap(&v, &hz, &mode);
    CHECK_EQ(v.on_b, 0);
    CHECK_EQ(hz, 14074000u);
    CHECK_EQ(v.hz, 146520000u);
    vfo_ab_copy(&v, hz, mode);          /* A=B: which one the radio is on stays */
    CHECK_EQ(v.on_b, 0);
    CHECK_EQ(v.hz, 14074000u);
    CHECK_EQ(v.mode, 1);
    /* the saved bytes */
    vfo_ab_load(&v, 7074000, 2, 1, can);
    CHECK_EQ(v.hz, 7074000u);
    CHECK_EQ(v.mode, 1);
    CHECK_EQ(v.on_b, 1);
    vfo_ab_load(&v, 0, 0, 0, can);      /* every older file */
    CHECK_EQ(v.hz, 0u);
    CHECK_EQ(v.on_b, 0);
    vfo_ab_load(&v, 0xFFFFFFFFu, 0xFF, 0xFF, can);
    CHECK_EQ(v.hz, 0u);
    CHECK_EQ(v.on_b, 0);
    vfo_ab_load(&v, 7074000, 0xFF, 1, can);
    CHECK_EQ(v.hz, 0u);
    return check_done("test_vfo_ab");
}

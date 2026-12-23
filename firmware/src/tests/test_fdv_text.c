/* fdv.h fdv_text_copy (#107, 2026-12-23 review): the screen and the
 * console read FreeDV's call text (fdv_status.text) while the voc task
 * (fdv.c on_text) writes it. The copy is whole and NUL-ended, or "" while
 * a write is under way; never half of two call signs. */
#include <string.h>
#include "host.h"
#include "fdv.h"

volatile struct fdv_status fdv_status;

/* the writer as fdv.c on_text: text_seq odd while it writes */
static void put(volatile struct fdv_status *s, const char *t, uint32_t ms)
{
    int n = (int)strlen(t);

    if (n > FDV_TEXT_LEN - 1)
        n = FDV_TEXT_LEN - 1;
    s->text_seq++;
    for (int i = 0; i < n; i++)
        s->text[i] = t[i];
    s->text[n] = 0;
    s->text_ms = ms;
    s->text_seq++;
}

int main(void)
{
    char out[FDV_TEXT_LEN];
    uint32_t ms = 99;

    /* nothing yet */
    CHECK_EQ(fdv_text_copy(&fdv_status, out, &ms), 0);
    CHECK_STR(out, "");
    CHECK_EQ((int)ms, 0);
    /* a call sign: whole, with its time */
    put(&fdv_status, "VA3BPF", 1234);
    CHECK_EQ(fdv_text_copy(&fdv_status, out, &ms), 6);
    CHECK_STR(out, "VA3BPF");
    CHECK_EQ((int)ms, 1234);
    CHECK_EQ(fdv_text_copy(&fdv_status, out, 0), 6);   /* the time not wanted */
    /* a write under way (the voc task stopped half through it: text_seq
       odd, "W1A" written over "VA3"): "" this time, not "W1ABPF" */
    fdv_status.text_seq++;
    memcpy((char *)fdv_status.text, "W1A", 3);
    CHECK_EQ(fdv_text_copy(&fdv_status, out, &ms), 0);
    CHECK_STR(out, "");
    CHECK_EQ((int)ms, 0);
    CHECK(strcmp(out, "W1ABPF") != 0);
    /* the write finished: the new one */
    fdv_status.text[3] = 0;
    fdv_status.text_ms = 2000;
    fdv_status.text_seq++;
    CHECK_EQ(fdv_text_copy(&fdv_status, out, &ms), 3);
    CHECK_STR(out, "W1A");
    CHECK_EQ((int)ms, 2000);
    /* no NUL in the 16 bytes (a damaged status): 15 kept, NUL-ended */
    memset((char *)fdv_status.text, 'K', FDV_TEXT_LEN);
    CHECK_EQ(fdv_text_copy(&fdv_status, out, 0), FDV_TEXT_LEN - 1);
    CHECK_EQ((int)strlen(out), FDV_TEXT_LEN - 1);
    CHECK_EQ((int)sizeof fdv_status.text, FDV_TEXT_LEN);
    return check_done("test_fdv_text");
}

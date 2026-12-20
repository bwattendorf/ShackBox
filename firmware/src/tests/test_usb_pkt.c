/* The serial ports' bulk IN packets (drivers/usb_pkt.h, drivers/usb.c's
 * move_chan): every answer ends with a packet shorter than 64 bytes, so the
 * PC's driver hands it on at once. Fix 2026-12-20: an answer of whole
 * packets (netterm's 192 bytes) ended with a full packet, no zero-length
 * one after it, and the PC waited for the next line typed. */
#include "host.h"
#include "../drivers/usb_pkt.h"

#define MAXP 64

/* sends @n bytes queued at once, as move_chan does packet by packet, and
 * returns the packets' lengths in @len, their number as the result */
static int send(unsigned n, int *len, int max)
{
    unsigned queued = n;
    int zlp_due = 0, k = 0;

    for (;;) {
        int l = usb_next_in_len(queued, zlp_due, MAXP);

        if (l < 0 || k >= max)
            break;
        len[k++] = l;
        queued -= (unsigned)l;
        zlp_due = l == MAXP;
    }
    return k;
}

static void ends_short(unsigned n)
{
    int len[64], k = send(n, len, 64);
    unsigned sum = 0;

    CHECK(k >= 1);
    for (int i = 0; i < k; i++)
        sum += (unsigned)len[i];
    CHECK(sum == n);                    /* every byte, once */
    CHECK(k >= 1 && len[k - 1] < MAXP); /* the transfer ends: a short packet */
    for (int i = 0; i + 1 < k; i++)
        CHECK(len[i] == MAXP);          /* only the last one short */
}

static void netterm(void)
{
    int len[8], k = send(192, len, 8);

    CHECK(k == 4);
    CHECK(len[0] == 64 && len[1] == 64 && len[2] == 64);
    CHECK(k == 4 && len[3] == 0);       /* the zero-length packet */
}

static void nothing(void)
{
    CHECK(usb_next_in_len(0, 0, MAXP) == -1);   /* idle: nothing at all */
    CHECK(usb_next_in_len(0, 1, MAXP) == 0);
    CHECK(usb_next_in_len(5, 1, MAXP) == 5);    /* more bytes first: no ZLP between */
    CHECK(usb_next_in_len(200, 0, MAXP) == 64);
}

int main(void)
{
    for (unsigned n = 1; n <= 600; n++)
        ends_short(n);
    netterm();
    nothing();
    return check_done("test_usb_pkt");
}

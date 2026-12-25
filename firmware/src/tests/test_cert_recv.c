/* The certificate upload window (wifi/cert_recv.c, docs/LOGGING_DESIGN.md
 * B5.1): a file is taken ONLY while the operator has the LOAD screen open
 * (a 5-minute window), ONE file, 16 kB at most, in RAM, and the buffer is
 * wiped when it is done, cancelled, timed out or the page closes. No real
 * certificate: made-up bytes. */
#include "host.h"
#include "../wifi/cert_recv.h"

static struct cert_recv R;

/* buf is all zeros? */
static int wiped(const struct cert_recv *r)
{
    for (uint32_t i = 0; i < CERT_RECV_MAX; i++)
        if (r->buf[i])
            return 0;
    return r->len == 0 && r->have == 0;
}

int main(void)
{
    static uint8_t file[2000];
    static uint8_t big[CERT_RECV_MAX + 1];
    const uint8_t *p;
    uint32_t len, i;

    for (i = 0; i < sizeof file; i++)
        file[i] = (uint8_t)(i * 7 + 1);
    for (i = 0; i < sizeof big; i++)
        big[i] = 0xAB;

    cert_recv_init(&R);

    /* with no window open, every offer is refused and nothing is held */
    CHECK(!cert_recv_waiting(&R, 1000));
    CHECK(cert_recv_offer(&R, file, 100, 1000) == CERT_RECV_CLOSED);
    CHECK(!cert_recv_held(&R, &p, &len));
    CHECK(cert_recv_secs_left(&R, 1000) == 0);

    /* open the window: now waiting, about 300 s left */
    cert_recv_open(&R, 1000);
    CHECK(cert_recv_waiting(&R, 1000));
    CHECK(cert_recv_secs_left(&R, 1000) == 300);
    CHECK(cert_recv_secs_left(&R, 1000 + 290000) == 10);

    /* an empty body and an over-size body are refused, nothing held */
    CHECK(cert_recv_offer(&R, file, 0, 2000) == CERT_RECV_EMPTY);
    CHECK(cert_recv_offer(&R, big, sizeof big, 2000) == CERT_RECV_TOOBIG);
    CHECK(!cert_recv_held(&R, &p, &len));
    CHECK(cert_recv_waiting(&R, 2000));          /* still open after a bad try */

    /* a good file: held, the window stops taking files */
    CHECK(cert_recv_offer(&R, file, sizeof file, 3000) == CERT_RECV_OK);
    CHECK(cert_recv_held(&R, &p, &len) && len == sizeof file);
    for (i = 0; i < sizeof file; i++)
        CHECK(p[i] == file[i]);
    CHECK(!cert_recv_waiting(&R, 3000));          /* no longer waiting */

    /* a SECOND file is refused while one is held */
    CHECK(cert_recv_offer(&R, file, 10, 3100) == CERT_RECV_CLOSED);
    CHECK(cert_recv_held(&R, &p, &len) && len == sizeof file);   /* the first still held */

    /* the radio takes it and wipes: nothing held, buffer zeroed */
    cert_recv_wipe(&R);
    CHECK(!cert_recv_held(&R, &p, &len));
    CHECK(wiped(&R));
    CHECK(cert_recv_offer(&R, file, 100, 3200) == CERT_RECV_CLOSED);  /* window gone */

    /* the window times out with no file: tick shuts it, no file ever held */
    cert_recv_open(&R, 10000);
    CHECK(cert_recv_tick(&R, 10000 + 299000) == 0);       /* not yet */
    CHECK(cert_recv_waiting(&R, 10000 + 299000));
    CHECK(cert_recv_offer(&R, file, 100, 10000 + 299000) == CERT_RECV_OK);
    /* that one arrived in time; reopen and let it lapse instead */
    cert_recv_open(&R, 20000);
    CHECK(cert_recv_tick(&R, 20000 + 299999) == 0);
    CHECK(cert_recv_tick(&R, 20000 + 300000) == 1);       /* shut on time-out */
    CHECK(cert_recv_tick(&R, 20000 + 400000) == 0);       /* already shut */
    CHECK(!cert_recv_waiting(&R, 20000 + 300000));
    CHECK(cert_recv_offer(&R, file, 100, 20000 + 300001) == CERT_RECV_CLOSED);
    CHECK(wiped(&R));

    /* opening again drops a file held from before (a cancel-and-restart) */
    cert_recv_open(&R, 30000);
    CHECK(cert_recv_offer(&R, file, sizeof file, 30100) == CERT_RECV_OK);
    cert_recv_open(&R, 40000);                    /* operator opened LOAD NEW again */
    CHECK(!cert_recv_held(&R, &p, &len));         /* the old file is gone */
    CHECK(cert_recv_waiting(&R, 40000));

    /* the tick wrap-safe across a 32-bit roll. open at 0xFFFF0000, so the
     * 5-minute deadline (0xFFFF0000 + 300000) wraps to 0x000393E0 */
    cert_recv_init(&R);
    cert_recv_open(&R, 0xFFFF0000u);
    CHECK(cert_recv_waiting(&R, 0xFFFF0000u));
    CHECK(cert_recv_waiting(&R, 0x00030000u));    /* 196608 < deadline: still within 5 min */
    CHECK(cert_recv_tick(&R, 0x00030000u) == 0);  /* not yet */
    CHECK(cert_recv_tick(&R, 0x00050000u) == 1);  /* 327680 >= deadline: shut, wrap-safe */

    return check_done("test_cert_recv");
}

/* kit_disc: the FM discriminator to a receive-only card app
 * (apps/kit/kit_disc.c) with the real tx_guard: every keying refused from
 * before the listener is set until after it is let go, the listener given
 * the receiver's samples whole and in order and never the transmit audio. */
#include "host.h"
#include "rtos.h"
#include "../apps/kit/kit_disc.c"

void (*scope_rx_sample)(int tag, int16_t s);

static int starts, got, sum, refused_at_start;
static void rx_start(void) { starts++; refused_at_start = tx_guard_rx_page(); }
static void rx_samples(const int16_t *x, int n)
{
    got += n;
    for (int i = 0; i < n; i++)
        sum = sum * 31 + x[i];
}
static const struct dv_listen one = { "one", rx_start, rx_samples }, two = { "two", rx_start, rx_samples };

static void feed(int tag, int n, int from)
{
    for (int i = 0; i < n; i++)
        scope_rx_sample(tag, (int16_t)(from + i));
}

int main(void)
{
    int want_sum = 0;

    tx_guard_init();
    CHECK_EQ(kit_disc_start(), 0);
    CHECK_EQ(kit_disc_start(), 0);      /* once */
    CHECK_EQ(host_tasks_made, 1);
    CHECK_EQ(tx_guard_rx_page(), 0);
    /* no listener: nothing kept for one that comes */
    feed(SCOPE_TAG_RX, 100, 1);
    turn();
    CHECK_EQ(starts, 0);
    /* set: refused at once, before its first turn */
    voc_link_listen(&one);
    CHECK_EQ(tx_guard_rx_page(), 1);
    CHECK(voc_link_listener() == &one);
    turn();
    CHECK_EQ(starts, 1);
    CHECK_EQ(refused_at_start, 1);
    CHECK_EQ(got, 0);
    /* whole and in order, more than a batch; the transmit audio not */
    feed(SCOPE_TAG_RX, 700, 5);
    feed(SCOPE_TAG_MIC, 50, 9);
    turn();
    CHECK_EQ(got, 700);
    for (int i = 0; i < 700; i++)
        want_sum = want_sum * 31 + 5 + i;
    CHECK_EQ(sum, want_sum);
    /* another listener: from its start, nothing of before */
    feed(SCOPE_TAG_RX, 30, 0);
    voc_link_listen(&two);
    turn();
    CHECK_EQ(starts, 2);
    CHECK_EQ(got, 700);
    CHECK_EQ(tx_guard_rx_page(), 1);
    /* a full ring drops, and says so */
    for (unsigned i = 0; i < RING + 7; i++)
        scope_rx_sample(SCOPE_TAG_RX, 0);
    CHECK_EQ(kit_disc_lost(), 7u);
    /* let go: allowed again, and nothing more given */
    voc_link_listen(0);
    CHECK_EQ(tx_guard_rx_page(), 0);
    got = 0;
    turn();
    CHECK_EQ(got, 0);
    CHECK(voc_link_listener() == 0);
    return check_done("kit_disc");
}

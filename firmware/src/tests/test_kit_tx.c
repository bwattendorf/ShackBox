/* kit_tx: the shared transmit path's FREQ modes sent in a card app
 * (apps/kit/kit_tx.c): the tones go out while keyed for gen_tx's mode and
 * then only, the transmitter held on for the signal's end and let go at
 * once when the mode is over or gone; nothing here asks for a
 * transmission. JS8.BIN had no such task: its mode never got a sample. */
#include "host.h"
#include "rtos.h"
#include "../apps/kit/kit_tx.c"

struct radio_state radio;
volatile int radio_tx_hold, radio_tx_end;
volatile int radio_want_tx = 77;        /* never written here */
void (*scope_rx_sample)(int tag, int16_t s);
static uint32_t now;
uint32_t ticks(void) { return now; }

static int starts, stops, asked, ends_at;
static int line_started, put_n, put_step, ahead = 20, polls;
static int16_t last_out;
void play_audio_start(void) { line_started++; }
int play_tx_put(const int16_t *s, int n, int step)
{
    put_n += n;
    put_step = step;
    last_out = s[n - 1];
    return n;
}
int play_ahead_ms(void) { return ahead; }
void play_poll(void) { polls++; }

static void m_start(void) { starts++; asked = 0; }
static void m_stop(void) { stops++; }
static int m_sample(int16_t s, int16_t *out)
{
    for (int k = 0; k < LINK_TX_PER; k++)
        out[k] = (int16_t)(1000 + s);
    return ++asked < ends_at;
}
static const struct dv_mode fake = { .name = "x", .tx_start = m_start, .tx_sample = m_sample, .tx_stop = m_stop };
static const struct dv_mode *now_mode;
const struct dv_mode *gen_tx_voc_mode(void) { return now_mode; }

/* @ms of the DSP's transmit audio, a turn each 5 ms */
static void keyed(int ms)
{
    for (int t = 0; t < ms; t += POLL_MS) {
        for (int i = 0; i < 8 * POLL_MS; i++)
            scope_rx_sample(SCOPE_TAG_MIC, 5);
        now += POLL_MS * TICKS_PER_MS;
        turn();
    }
}

static void idle(int ms)
{
    for (int t = 0; t < ms; t += POLL_MS) {
        now += POLL_MS * TICKS_PER_MS;
        turn();
    }
}

int main(void)
{
    struct kit_tx_stats s;

    radio.mode = RADIO_USB;
    kit_tx_poll();
    CHECK_EQ(polls, 0);                 /* not started: the sound line left alone */
    CHECK_EQ(kit_tx_start(), 0);
    CHECK_EQ(kit_tx_start(), 0);        /* once */
    CHECK_EQ(host_tasks_made, 1);
    kit_tx_poll();
    CHECK_EQ(polls, 1);

    /* keyed by the PTT, no mode of gen_tx's: nothing of ours goes out */
    keyed(100);
    CHECK_EQ(put_n, 0);
    CHECK_EQ(radio_tx_hold, 0);
    /* a mode asked for, the radio not keyed: nothing yet */
    now_mode = &fake;
    ends_at = 1 << 30;
    idle(200);
    CHECK_EQ(starts, 0);
    CHECK_EQ(radio_tx_hold, 0);
    /* keyed: started once, three samples at 24 kHz for each of the audio's */
    keyed(500);
    CHECK_EQ(starts, 1);
    CHECK_EQ(line_started, 1);
    CHECK_EQ(put_n, 500 * 8 * LINK_TX_PER);
    CHECK_EQ(put_step, LINK_STEP);
    CHECK_EQ(last_out, 1005);
    CHECK_EQ(radio_tx_hold, 1);
    kit_tx_stats(&s);
    CHECK_EQ(s.sending, 1);
    CHECK_EQ(s.lost, 0u);
    /* the end asked by the radio: the mode told once, the hold kept */
    radio_tx_end = 1;
    keyed(50);
    CHECK_EQ(stops, 1);
    CHECK_EQ(radio_tx_hold, 1);
    /* all out: let go once the line has played it (20 + 15 ms), not before */
    ends_at = 0;
    keyed(POLL_MS);
    keyed(20);
    CHECK_EQ(radio_tx_hold, 1);
    keyed(20);
    CHECK_EQ(radio_tx_hold, 0);
    CHECK_EQ(stops, 1);
    now_mode = 0;
    radio_tx_end = 0;
    idle(10);

    /* the mode gone in the middle (STOP, Transmit OFF, the SWR trip): let go at the next turn */
    now_mode = &fake;
    ends_at = 1 << 30;
    keyed(100);
    CHECK_EQ(starts, 2);
    CHECK_EQ(radio_tx_hold, 1);
    now_mode = 0;
    put_n = 0;
    keyed(POLL_MS);
    CHECK_EQ(radio_tx_hold, 0);
    CHECK_EQ(put_n, 0);
    /* the radio unkeyed under it: let go after the gap, the next one from its start */
    now_mode = &fake;
    keyed(50);
    CHECK_EQ(starts, 3);
    idle(TX_GAP_MS + 2 * POLL_MS);
    CHECK_EQ(radio_tx_hold, 0);
    keyed(50);
    CHECK_EQ(starts, 4);
    now_mode = 0;
    idle(10);
    /* a voice mode on the radio: not this task's */
    now_mode = &fake;
    radio.mode = RADIO_DMR;
    keyed(50);
    CHECK_EQ(starts, 4);
    CHECK_EQ(radio_tx_hold, 0);
    radio.mode = RADIO_USB;
    /* the receive samples never used; a full ring drops, and says so */
    now_mode = 0;
    turn();
    scope_rx_sample(SCOPE_TAG_RX, 1);
    CHECK(wr == rd);
    for (unsigned i = 0; i < RING + 10; i++)
        scope_rx_sample(SCOPE_TAG_MIC, 1);
    kit_tx_stats(&s);
    CHECK_EQ(s.lost, 10u);
    CHECK_EQ(radio_want_tx, 77);        /* it never asks for the transmitter */
    return check_done("kit_tx");
}

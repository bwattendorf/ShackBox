/* SET > Function > MOD Input (drivers/mod_in.h, issue #205) */
#include "host.h"
#include "mod_in.h"
#include "radio.h"

struct radio_state radio;
struct radio_tx_state radio_tx;
void (*volatile radio_net_ptt)(int edge);
static int tx_on = 1, link = 1;
int tx_guard_enabled(void) { return tx_on; }
int usb_civ_ready(void) { return link; }
static int dtr;                         /* a program has the port open and says so */
int usb_civ_dtr(void) { return dtr; }
static void net(int edge) { (void)edge; }

/* the PC's PTT: a button beside the hand microphone's, only with USB chosen */
static void pc_ptt(void)
{
    for (int m = 0; m <= RADIO_NXDN96; m++)
        for (int k = 0; k < 64; k++) {          /* each thing that must refuse it, alone and together */
            int usb = k & 1, open = k >> 1 & 1, want;

            mod_in_load(0);
            radio.mode = m;
            mod_in_set(usb);
            mod_in_unlock(open);
            tx_on = k >> 2 & 1;
            link = k >> 3 & 1;
            radio_tx.on = k >> 4 & 1;
            radio_net_ptt = k >> 5 ? net : 0;
            want = usb && open && tx_on && link && !radio_tx.on && !radio_net_ptt && mod_in_ptt_src(m) == 3;
            CHECK_EQ(mod_in_pc_ptt(1), want ? 0 : -1);
            CHECK_EQ(mod_in_pc_held(), want);
            CHECK_EQ(mod_in_pc_ptt(0), usb && open ? 0 : -1);
            CHECK_EQ(mod_in_pc_held(), 0);
        }
    radio.mode = RADIO_USB;
    radio_tx.on = 0;
    radio_net_ptt = 0;
    tx_on = link = 1;
    for (int how = 0; how < 5; how++) {         /* held, on the air; each way it ends, and it stays ended */
        mod_in_load(0);
        mod_in_set(1);
        mod_in_unlock(1);
        CHECK_EQ(mod_in_pc_ptt(1), 0);
        radio_tx.on = 1;
        CHECK_EQ(mod_in_pc_ptt(1), 0);          /* said twice */
        CHECK_EQ(mod_in_pc_held(), 1);
        if (how == 0)
            mod_in_pc_ptt(0);
        else if (how == 1)
            link = 0;                           /* the cable out */
        else if (how == 2)
            mod_in_set(0);
        else if (how == 3)
            mod_in_unlock(0);
        else
            mod_in_load(MOD_IN_SAVED_USB);
        CHECK_EQ(mod_in_pc_held(), 0);
        link = 1;
        CHECK_EQ(mod_in_pc_held(), 0);
        radio_tx.on = 0;
    }
}

/* the program that keyed closes its port (or crashes): let go at once. One
 * that never raised DTR cannot be seen closing: the time-out timer's */
static void pc_closed(void)
{
    static const struct { int before, after, held; } t[] = {
        { 1, 1, 1 }, { 1, 0, 0 }, { 0, 0, 1 }, { 0, 1, 1 },
    };

    for (int i = 0; i < 4; i++) {
        mod_in_load(0);
        mod_in_set(1);
        mod_in_unlock(1);
        dtr = t[i].before;
        CHECK_EQ(mod_in_pc_ptt(1), 0);
        CHECK_EQ(mod_in_pc_held(), 1);
        dtr = t[i].after;
        CHECK_EQ(mod_in_pc_held(), t[i].held);
        CHECK_EQ(mod_in_pc_held(), t[i].held);
        dtr = 0;                                /* raised after the key-up, then closed: let go too */
        CHECK_EQ(mod_in_pc_held(), t[i].before || t[i].after ? 0 : 1);
        dtr = 1;                                /* opened again: not keyed by that */
        CHECK_EQ(mod_in_pc_held(), t[i].before || t[i].after ? 0 : 1);
        mod_in_pc_ptt(0);
        dtr = 0;
        CHECK_EQ(mod_in_pc_ptt(1), 0);          /* the next key-up is its own: an old DTR forgotten */
        CHECK_EQ(mod_in_pc_held(), 1);
        mod_in_pc_ptt(0);
    }
}

int main(void)
{
    int voice[RADIO_NXDN96 + 1] = { 0 };

    voice[RADIO_LSB] = voice[RADIO_USB] = voice[RADIO_AM] = voice[RADIO_FM] = 1;
    CHECK_EQ(RADIO_TX_AUDIO_MIC, 0);    /* the SHARC's 7B word's sources (dsp/main.c) */
    CHECK_EQ(RADIO_TX_AUDIO_USB, 3);
    /* only the one saved value is USB: an older file, a damaged byte: MIC */
    for (int v = 0; v < 256; v++) {
        mod_in_load((uint8_t)v);
        CHECK_EQ(mod_in_usb(), v == MOD_IN_SAVED_USB);
        CHECK_EQ(mod_in_saved(), v == MOD_IN_SAVED_USB ? v : 0);
        CHECK_EQ(mod_in_locked(), !MOD_USB_BENCHED);
    }
    for (int usb = 0; usb < 2; usb++)
        for (int open = 0; open < 2; open++) {
            mod_in_load(0);
            mod_in_set(usb);
            mod_in_unlock(open);
            for (int m = -1; m <= RADIO_NXDN96 + 1; m++)
                CHECK_EQ(mod_in_ptt_src(m), usb && open && m >= 0 && m <= RADIO_NXDN96 && voice[m] ? 3 : 0);
        }
    pc_ptt();
    mod_in_load(MOD_IN_SAVED_USB);      /* a start: the bench's unlock is over */
    CHECK_EQ(mod_in_locked(), !MOD_USB_BENCHED);
    pc_closed();
    return check_done("test_mod_in");
}

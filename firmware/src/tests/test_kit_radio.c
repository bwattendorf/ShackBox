/* The radio kit (apps/kit/kit_radio.c): every call names a receiver, one
 * that is not there is refused and changes nothing; a frequency or mode
 * the radio has not is refused; what is asked for is what kit_rx_get says
 * at once; the audio goes to the one who asked, while asked. Receive
 * only: no keying, no Transmit, no power anywhere in it. */
#include "host.h"
#include "../apps/kit/kit_radio.c"

struct radio_state radio;
struct radio_keyer radio_key;
volatile uint32_t radio_want_hz;
volatile int radio_link_wide;
volatile int radio_want_mode = -1, radio_want_rf_gain = -1, radio_want_preamp = -1, radio_want_volume = -1;
void radio_sql(int v) { radio.sql = v; }
static int requests, audio = -1, audio_who, att_ok = 1;

int radio_can_tune(uint32_t hz) { return hz >= 30000 && hz <= 470000000; }
int radio_mode_ok(int mode, uint32_t hz)
{
    return mode >= 0 && mode < RADIO_FDV && radio_can_tune(hz) && (mode != RADIO_WFM || hz >= 76000000);
}
int radio_smeter_db(int m) { return m - 256; }
int radio_func_ok(int func, int mode) { return func == RADIO_FUNC_ATT && att_ok; }
void radio_request(uint32_t hz, int mode)
{
    radio_want_hz = hz;
    radio_want_mode = mode;
    requests++;
}
void radio_audio_use(int who, int on)
{
    audio_who = who;
    audio = on;
}

static int heard, last;
static void take(int16_t s) { heard++, last = s; }

int main(void)
{
    static const int bad_rx[] = { -1, 1, 2, 255, 1 << 30 };
    struct kit_rx r;

    CHECK_EQ(kit_rx_count(), 1);
    radio.smeter = 256;
    CHECK_EQ(kit_rx_get(KIT_RX_MAIN, &r), 0);
    CHECK_EQ(r.up, 0);                          /* the radio not started: said */
    CHECK_EQ(r.s_db, KIT_S_NONE);
    radio.hz = 14074000;
    radio.mode = RADIO_USB;
    radio.smeter = -1;
    radio.preamp = RADIO_ATT;
    radio.rf_gain = 200;
    CHECK_EQ(kit_rx_get(KIT_RX_MAIN, &r), 0);
    CHECK_EQ(r.up, 1);
    CHECK_EQ(r.s_db, KIT_S_NONE);               /* no reading yet */
    CHECK_EQ(r.hz, 14074000);
    CHECK_EQ(r.cw_pitch, 600);
    CHECK_EQ(r.att, 1);
    CHECK_EQ(r.rf_gain, 200);
    radio.smeter = 256;
    radio.squelch_open = 1;
    radio_key.pitch = 700;
    kit_rx_get(KIT_RX_MAIN, &r);
    CHECK_EQ(r.up, 1);
    CHECK_EQ(r.s_db, 0);
    CHECK_EQ(r.open, 1);
    CHECK_EQ(r.cw_pitch, 700);

    CHECK_EQ(kit_rx_tune(KIT_RX_MAIN, 518000, KIT_MODE_KEEP), 0);
    kit_rx_get(KIT_RX_MAIN, &r);
    CHECK_EQ(r.hz, 518000);                     /* at once, before the radio is there */
    CHECK_EQ(r.mode, KIT_USB);
    CHECK_EQ(kit_rx_tune(KIT_RX_MAIN, 131550000, KIT_AM), 0);
    CHECK_EQ(radio_want_mode, RADIO_AM);
    CHECK_EQ(requests, 2);
    CHECK_EQ(kit_rx_tune(KIT_RX_MAIN, 900000000, KIT_FM), -1);
    CHECK_EQ(kit_rx_tune(KIT_RX_MAIN, 7000000, KIT_WFM), -1);
    CHECK_EQ(kit_rx_tune(KIT_RX_MAIN, 7000000, 99), -1);
    CHECK_EQ(kit_rx_tune(KIT_RX_MAIN, 7000000, -2), -1);
    CHECK_EQ(requests, 2);
    CHECK_EQ(kit_rx_can(KIT_RX_MAIN, 131550000, KIT_AM), 1);
    CHECK_EQ(kit_rx_can(KIT_RX_MAIN, 1000, KIT_AM), 0);

    CHECK_EQ(kit_rx_rf_gain(KIT_RX_MAIN, 256), -1);
    CHECK_EQ(kit_rx_rf_gain(KIT_RX_MAIN, -1), -1);
    CHECK_EQ(radio_want_rf_gain, -1);
    CHECK_EQ(kit_rx_rf_gain(KIT_RX_MAIN, 128), 0);
    CHECK_EQ(radio_want_rf_gain, 128);
    CHECK_EQ(kit_rx_att(KIT_RX_MAIN, 1), 0);
    CHECK_EQ(radio_want_preamp, RADIO_ATT);
    CHECK_EQ(kit_rx_att(KIT_RX_MAIN, 0), 0);
    CHECK_EQ(radio_want_preamp, RADIO_PAMP_OFF);
    CHECK_EQ(kit_rx_volume(KIT_RX_MAIN, 256), -1);
    CHECK_EQ(kit_rx_volume(KIT_RX_MAIN, 40), 0);
    CHECK_EQ(kit_rx_sql(KIT_RX_MAIN, -1), -1);
    CHECK_EQ(kit_rx_sql(KIT_RX_MAIN, 30), 0);
    kit_rx_get(KIT_RX_MAIN, &r);
    CHECK_EQ(r.volume, 40);                     /* as asked, at once */
    CHECK_EQ(r.rf_gain, 128);
    CHECK_EQ(r.sql, 30);
    att_ok = 0;                                 /* a band without it */
    kit_rx_get(KIT_RX_MAIN, &r);
    CHECK_EQ(r.att, -1);
    CHECK_EQ(kit_rx_att(KIT_RX_MAIN, 1), -1);
    CHECK_EQ(radio_want_preamp, RADIO_PAMP_OFF);
    att_ok = 1;

    kit_rx_sample(KIT_RX_MAIN, 5);              /* nobody asked: nothing */
    CHECK_EQ(kit_rx_audio(KIT_RX_MAIN, take), 0);
    CHECK_EQ(audio, 1);
    CHECK_EQ(audio_who, RADIO_AUDIO_RXAPP);
    kit_rx_sample(KIT_RX_MAIN, 7);
    kit_rx_sample(1, 9);                        /* another receiver's is not the main's */
    CHECK_EQ(heard, 1);
    CHECK_EQ(last, 7);
    CHECK_EQ(kit_rx_audio(KIT_RX_MAIN, 0), 0);
    CHECK_EQ(audio, 0);
    kit_rx_sample(KIT_RX_MAIN, 8);
    CHECK_EQ(heard, 1);

    /* a receiver that is not there: refused, and the main one untouched */
    requests = 0;
    audio = -1;
    for (unsigned i = 0; i < sizeof bad_rx / sizeof bad_rx[0]; i++) {
        r.up = 1;
        r.hz = 1;
        CHECK_EQ(kit_rx_get(bad_rx[i], &r), -1);
        CHECK_EQ(r.up, 0);
        CHECK_EQ(r.hz, 0);
        CHECK_EQ(kit_rx_tune(bad_rx[i], 7074000, KIT_USB), -1);
        CHECK_EQ(kit_rx_can(bad_rx[i], 7074000, KIT_USB), 0);
        CHECK_EQ(kit_rx_rf_gain(bad_rx[i], 10), -1);
        CHECK_EQ(kit_rx_volume(bad_rx[i], 10), -1);
        CHECK_EQ(kit_rx_sql(bad_rx[i], 10), -1);
        CHECK_EQ(kit_rx_att(bad_rx[i], 1), -1);
        CHECK_EQ(kit_rx_audio(bad_rx[i], take), -1);
    }
    CHECK_EQ(requests, 0);
    CHECK_EQ(audio, -1);
    CHECK_EQ(radio_want_rf_gain, 128);
    CHECK_EQ(radio_want_volume, 40);
    CHECK_EQ(radio.sql, 30);

    CHECK_STR(kit_mode_name(KIT_CWR), "CW-R");
    CHECK_STR(kit_mode_name(RADIO_NXDN96), "NXDN96");
    CHECK_STR(kit_mode_name(-1), "");
    CHECK_STR(kit_mode_name(RADIO_MODES), "");
    /* the 20 kHz wide discriminator (AIS): DMR's receive mode and the wide
     * channel, said back as asked; any other tune, the same path narrow
     * among them, takes the width off; a mode kept leaves it */
    CHECK_EQ(kit_rx_can(KIT_RX_MAIN, 161975000, KIT_DISC_25K), 1);
    CHECK_EQ(radio_link_wide, 0);
    CHECK_EQ(kit_rx_tune(KIT_RX_MAIN, 161975000, KIT_DISC_25K), 0);
    CHECK_EQ(radio_want_mode, RADIO_DMR);
    CHECK_EQ(radio_link_wide, 1);
    CHECK_EQ(kit_rx_get(KIT_RX_MAIN, &r), 0);
    CHECK_EQ(r.mode, KIT_DISC_25K);
    CHECK_EQ(kit_mode_channel(r.mode), 1);
    CHECK_STR(kit_mode_name(r.mode), "DMR");
    CHECK_EQ(kit_rx_tune(KIT_RX_MAIN, 162025000, KIT_MODE_KEEP), 0);
    CHECK_EQ(radio_link_wide, 1);
    radio_want_mode = RADIO_DMR;
    CHECK_EQ(kit_rx_tune(KIT_RX_MAIN, 500000000, KIT_DISC_12K5), -1);
    CHECK_EQ(radio_link_wide, 1);               /* refused: nothing changed */
    CHECK_EQ(kit_rx_tune(KIT_RX_MAIN, 161975000, KIT_DISC_12K5), 0);
    CHECK_EQ(radio_link_wide, 0);
    CHECK_EQ(kit_rx_get(KIT_RX_MAIN, &r), 0);
    CHECK_EQ(r.mode, KIT_DISC_12K5);
    CHECK_EQ(kit_rx_tune(KIT_RX_MAIN, 161975000, KIT_DISC_25K), 0);
    CHECK_EQ(kit_rx_tune(KIT_RX_MAIN, 14074000, RADIO_USB), 0);
    CHECK_EQ(radio_link_wide, 0);
    return check_done("kit_radio");
}

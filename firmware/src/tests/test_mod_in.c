/* SET > Function > MOD Input (drivers/mod_in.h, issue #205) */
#include "host.h"
#include "mod_in.h"
#include "radio.h"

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
    mod_in_load(MOD_IN_SAVED_USB);      /* a start: the bench's unlock is over */
    CHECK_EQ(mod_in_locked(), !MOD_USB_BENCHED);
    return check_done("test_mod_in");
}

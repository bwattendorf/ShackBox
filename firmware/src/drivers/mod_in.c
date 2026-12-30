/* whose sound the PTT sends (mod_in.h) */
#include "mod_in.h"
#include "radio.h"

static volatile uint8_t usb, open_ = MOD_USB_BENCHED;

void mod_in_load(uint8_t saved)
{
    usb = saved == MOD_IN_SAVED_USB;
    open_ = MOD_USB_BENCHED;
}

uint8_t mod_in_saved(void)
{
    return usb ? MOD_IN_SAVED_USB : 0;
}

void mod_in_set(int on)
{
    usb = on != 0;
}

int mod_in_usb(void)
{
    return usb;
}

int mod_in_locked(void)
{
    return !open_;
}

void mod_in_unlock(int on)
{
    open_ = on != 0;
}

int mod_in_ptt_src(int mode)
{
    if (!usb || !open_)
        return RADIO_TX_AUDIO_MIC;
    switch (mode) {
    case RADIO_LSB:
    case RADIO_USB:
    case RADIO_AM:
    case RADIO_FM:
        return RADIO_TX_AUDIO_USB;
    default:                            /* digital voice, CW, RTTY: as ever */
        return RADIO_TX_AUDIO_MIC;
    }
}

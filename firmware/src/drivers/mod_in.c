/* whose sound the PTT sends (mod_in.h) */
#include "mod_in.h"
#include "radio.h"
#include "tx_guard.h"
#include "usb.h"

static volatile uint8_t usb, open_ = MOD_USB_BENCHED;
static volatile uint8_t pc_down;        /* the PC's PTT held */
static volatile uint8_t pc_dtr;         /* DTR seen raised since then: its fall is the program gone */

void mod_in_load(uint8_t saved)
{
    usb = saved == MOD_IN_SAVED_USB;
    open_ = MOD_USB_BENCHED;
    pc_down = 0;
}

uint8_t mod_in_saved(void)
{
    return usb ? MOD_IN_SAVED_USB : 0;
}

void mod_in_set(int on)
{
    usb = on != 0;
    if (!usb)
        pc_down = 0;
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
    if (!open_)
        pc_down = 0;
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

int mod_in_pc_ptt(int on)
{
    if (!on) {
        int was = pc_down;

        pc_down = 0;
        return was || (usb && open_) ? 0 : -1;
    }
    if (mod_in_ptt_src(radio.mode) != RADIO_TX_AUDIO_USB || !tx_guard_enabled() || radio_net_ptt || !usb_civ_ready())
        return -1;
    if (pc_down)
        return 0;                       /* said twice */
    if (radio_tx.on)
        return -1;                      /* the hand microphone's, or something else */
    pc_dtr = 0;
    pc_down = 1;
    return 0;
}

int mod_in_pc_held(void)
{
    if (pc_down && !usb_civ_ready())
        pc_down = 0;                    /* the cable out, the PC gone: let go */
    if (pc_down) {
        if (usb_civ_dtr())
            pc_dtr = 1;
        else if (pc_dtr)
            pc_down = 0;                /* the program closed the port, or crashed: let go */
    }
    return pc_down;
}

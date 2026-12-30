/* DSB and ISB receive: see ssb_rx.h */
#include "ssb_rx.h"
#include "radio.h"
#include "tx_guard.h"

static volatile uint8_t how, side, other;
static volatile uint8_t isb_open = ISB_TX_BENCHED;

int ssb_rx_how(void)
{
    return how;
}

int ssb_rx_listen(void)
{
    return side;
}

int ssb_rx_set(int h, int l, int ours)
{
    if (l < 0)
        l = side;
    if (h < 0 || h >= SSBRX_N || l >= SSBRX_LISTEN_N)
        return -1;
    if (h != SSBRX_SSB && !ours)
        return -1;                      /* stock's SHARC program has no such receiver */
    if ((h != how || l != side) && tx_guard_keyed_now())
        return -1;                      /* not while transmitting */
    if (h == SSBRX_ISB) {
        tx_guard_set_rx_only(1);        /* refused first, then chosen */
        side = (uint8_t)l;
        how = (uint8_t)h;
        if (isb_open) {
            tx_guard_set_dsb(1);        /* both sidebands counted, then allowed */
            tx_guard_set_rx_only(0);
        } else {
            tx_guard_set_dsb(0);
        }
    } else if (h == SSBRX_DSB) {
        tx_guard_set_dsb(1);            /* both sidebands counted first, then chosen */
        side = (uint8_t)l;
        how = (uint8_t)h;
        tx_guard_set_rx_only(0);        /* DSB transmits (#115) */
    } else {
        side = (uint8_t)l;
        how = SSBRX_SSB;
        tx_guard_set_rx_only(0);        /* SSB again, then allowed */
        tx_guard_set_dsb(0);
    }
    return 0;
}

int ssb_rx_isb_locked(void)
{
    return !isb_open;
}

int ssb_rx_isb_unlock(int on)
{
    if (tx_guard_keyed_now())
        return -1;
    isb_open = on != 0;
    return how == SSBRX_ISB ? ssb_rx_set(SSBRX_ISB, -1, 1) : 0;         /* chosen again, by the new rule */
}

int ssb_rx_other(void)
{
    return other;
}

int ssb_rx_set_other(int pc)
{
    if (tx_guard_keyed_now())
        return -1;
    other = pc != 0;
    return 0;
}

int ssb_rx_isb_bits(int mode, int ours)
{
    if (!isb_open || how != SSBRX_ISB || !ssb_rx_active(mode, ours))
        return 0;
    return 0x20 | (mode == RADIO_LSB ? 0x10 : 0) | (other ? 0x08 : 0);
}

int ssb_rx_active(int mode, int ours)
{
    return ours && how != SSBRX_SSB && (mode == RADIO_LSB || mode == RADIO_USB);
}

uint32_t ssb_rx_code_word(int mode, int ours, uint32_t code)
{
    uint32_t c;

    if (!ssb_rx_active(mode, ours))
        return code;
    c = how == SSBRX_DSB ? SSBRX_CODE_DSB
        : side == SSBRX_UPPER ? SSBRX_CODE_ISB_U : side == SSBRX_LOWER ? SSBRX_CODE_ISB_L : SSBRX_CODE_ISB;
    return (code & 0xFF0000FFu) | c << 16 | c << 8;
}

uint32_t ssb_rx_passband_word(int mode, int ours)
{
    if (!ssb_rx_active(mode, ours))
        return 0;
    return how == SSBRX_DSB ? SSBRX_WORD_DSB : SSBRX_WORD_ISB;
}

const char *ssb_rx_name(int mode, int ours)
{
    if (!ssb_rx_active(mode, ours))
        return 0;
    if (how == SSBRX_DSB)
        return "DSB";
    return side == SSBRX_UPPER ? "ISB-U" : side == SSBRX_LOWER ? "ISB-L" : "ISB";
}

int ssb_rx_touch(int row, int ours)
{
    if (row == SSBRX_ROW_RX)
        return ssb_rx_set((how + 1) % SSBRX_N, -1, ours);
    if (row == SSBRX_ROW_LISTEN)
        return ssb_rx_set(how, (side + 1) % SSBRX_LISTEN_N, ours);
    if (row == SSBRX_ROW_OTHER)
        return ssb_rx_set_other(!other);
    return -1;
}

void ssb_rx_init(void)
{
    how = SSBRX_SSB;
    side = SSBRX_BOTH;
    other = 0;
    isb_open = ISB_TX_BENCHED;
    tx_guard_set_rx_only(0);
    tx_guard_set_dsb(0);
}

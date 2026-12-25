/* The scope's line for an app (kit_radio.h) on the IC-705. */
#include "kit_radio.h"
#include "radio.h"
#include "scope_rx.h"

int kit_rx_scope(int rx, struct kit_scope *out)
{
    uint32_t at = radio_rx_hz(radio.hz), span = (uint32_t)radio.scope_khz * 1000, c = radio_scope_centre(at);

    *out = (struct kit_scope){ 0 };
    if (rx != KIT_RX_MAIN || !radio.hz || !span || c < span / 2)
        return -1;
    out->line = scope_line();
    out->bins = SCOPE_BINS;
    out->lo_hz = c - span / 2;
    out->span_hz = span;
    out->at_hz = at;
    return 0;
}

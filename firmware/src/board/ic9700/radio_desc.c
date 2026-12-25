/* The IC-9700's description (board/radio_desc.h), from Icom's IC-9700 Basic
 * Manual (icomuk.co.uk, IC-9700_ENG_Basic_6.pdf: panel pages 1-1 to 1-3,
 * MAIN and SUB 3-2, satellite 7-1, specifications 11-1), read 2026-12-25,
 * and docs/ports/IC9700.md for the rest. Nothing here ran on an IC-9700.
 *
 * There is no board/ic9700/build.mk, so "make BOARD=ic9700" stops. */
#include "../radio_desc.h"

#define N(a) ((int)(sizeof a / sizeof a[0]))

/* The USA version's, the widest; the others receive less (p. 11-1). It
 * receives exactly where it transmits: nothing between the bands. */
static const struct radio_desc_band bands[] = {
    {  144000000,  148000000, "2 m" },
    {  430000000,  450000000, "70 cm" },
    { 1240000000, 1300000000, "23 cm" },
};

/* KEY_NONE: ShackBox has no such key. Where the 9700's key does something
 * else than the 705's key of a similar name, it is KEY_NONE too: its PBT
 * and kHz/M-CH are keys that give MULTI a job, and pushing an AF knob picks
 * the receiver. */
static const struct radio_desc_key keys[] = {
    { "POWER", KEY_NONE, 0, RD_ANY },
    { "TRANSMIT", KEY_NONE, 1, RD_ANY },    /* keys the radio by itself: for tx_guard */
    { "CALL/DR", KEY_CALL, 0, RD_ANY },
    { "VOX/BK-IN", KEY_VOX, 0, RD_ANY },
    { "NB", KEY_NONE, 0, RD_ANY },
    { "NR", KEY_NONE, 0, RD_ANY },
    { "NOTCH", KEY_NONE, 0, RD_ANY },
    { "P.AMP/ATT", KEY_NONE, 0, RD_ANY },
    { "M/S", KEY_NONE, 0, RD_MAIN },        /* the upper AF knob pushed: MAIN; held: swap */
    { "OFF", KEY_NONE, 0, RD_SUB },         /* the lower one: SUB; held: Dualwatch */
    { "MENU", KEY_MENU, 0, RD_ANY },
    { "FUNCTION", KEY_FUNCTION, 0, RD_ANY },
    { "M.SCOPE", KEY_MSCOPE, 0, RD_ANY },
    { "QUICK", KEY_QUICK, 0, RD_ANY },
    { "EXIT", KEY_EXIT, 0, RD_ANY },
    { "AFC/AUTO TUNE", KEY_AUTO_TUNE, 0, RD_ANY },
    { "SPEECH/LOCK", KEY_SPEECH, 0, RD_ANY },
    { "TONE/RX>CS", KEY_NONE, 0, RD_ANY },
    { "MPAD", KEY_MPAD, 0, RD_ANY },
    { "V/M", KEY_NONE, 0, RD_ANY },
    { "A/B", KEY_NONE, 0, RD_ANY },
    { "PBT", KEY_NONE, 0, RD_ANY },
    { "kHz/M-CH", KEY_NONE, 0, RD_ANY },
    { "RIT", KEY_RIT, 0, RD_ANY },
    { "SPLIT", KEY_NONE, 0, RD_ANY },
    { "MULTI/CLR", KEY_MULTI_PUSH, 0, RD_ANY },
    { "SCAN", KEY_SCAN, 0, RD_ANY },
    { "XFC", KEY_XFC, 0, RD_ANY },
    { "MIC UP", KEY_MIC_UP, 0, RD_ANY },
    { "MIC DN", KEY_MIC_DN, 0, RD_ANY },
};

/* two double knobs, one a receiver. Whether they are encoders or
 * potentiometers is not public. No PBT dial: MULTI does it. */
static const struct radio_desc_dial dials[] = {
    { "MAIN", DIAL_MAIN, RD_ANY },
    { "MULTI", DIAL_MULTI, RD_ANY },
    { "AF MAIN", DIAL_AF, RD_MAIN },
    { "RF/SQL MAIN", -1, RD_MAIN },
    { "AF SUB", -1, RD_SUB },
    { "RF/SQL SUB", -1, RD_SUB },
};

const struct radio_desc radio_desc_ic9700 = {
    .name = "IC-9700", .card_folder = "IC-9700", .civ_addr = 0xA2,
    /* transmits on MAIN, in split too; in satellite mode MAIN is the
     * downlink and SUB the uplink (p. 3-2, 7-1) */
    .receivers = 2, .tx_rx = RD_MAIN, .tx_rx_sat = RD_SUB,
    .bands = bands, .n_bands = N(bands),
    /* 4.3 inches as the 705's; the pixels are not published */
    .lcd_w = 480, .lcd_h = 272, .lcd_sure = RD_UNKNOWN,
    .keys = keys, .n_keys = N(keys), .dials = dials, .n_dials = N(dials),
    .wifi = RD_NO, .lan = RD_YES, .bluetooth = RD_NO, .gps = RD_NO,
    .battery = RD_NO, .sharc = RD_NO, .usb_to_cpu = RD_UNKNOWN,
};

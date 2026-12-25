/* The IC-705's description (board/radio_desc.h). The values the firmware
 * already holds elsewhere are taken from there or checked against it
 * (tests/test_radio_desc.c), so the two cannot drift apart. */
#include "../radio_desc.h"
#include "board.h"

#define N(a) ((int)(sizeof a / sizeof a[0]))

/* what drivers/radio_band.c tunes, in one piece */
static const struct radio_desc_band bands[] = {
    { 30000, 469999999, "30 kHz - 470 MHz" },
};

static const struct radio_desc_key keys[] = {
    { "MENU", KEY_MENU, 0, RD_ANY },
    { "FUNCTION", KEY_FUNCTION, 0, RD_ANY },
    { "M.SCOPE", KEY_MSCOPE, 0, RD_ANY },
    { "QUICK", KEY_QUICK, 0, RD_ANY },
    { "EXIT", KEY_EXIT, 0, RD_ANY },
    { "AUTO TUNE", KEY_AUTO_TUNE, 0, RD_ANY },
    { "XFC", KEY_XFC, 0, RD_ANY },
    { "SPEECH", KEY_SPEECH, 0, RD_ANY },
    { "VOX", KEY_VOX, 0, RD_ANY },
    { "CALL", KEY_CALL, 0, RD_ANY },
    { "RIT/dTX", KEY_RIT, 0, RD_ANY },
    { "MPAD", KEY_MPAD, 0, RD_ANY },
    { "SCAN", KEY_SCAN, 0, RD_ANY },
    { "TWIN PBT push", KEY_PBT_PUSH, 0, RD_ANY },
    { "MULTI push", KEY_MULTI_PUSH, 0, RD_ANY },
    { "AF/RF-SQL push", KEY_AF_PUSH, 0, RD_ANY },
    { "MIC UP", KEY_MIC_UP, 0, RD_ANY },
    { "MIC DN", KEY_MIC_DN, 0, RD_ANY },
    { "MIC V/M", KEY_MIC_VM, 0, RD_ANY },
    { "MIC 4th level", KEY_MIC_4, 0, RD_ANY },
};

static const struct radio_desc_dial dials[] = {
    { "MAIN", DIAL_MAIN, RD_ANY },
    { "PBT", DIAL_PBT, RD_ANY },
    { "AF", DIAL_AF, RD_ANY },
    { "MULTI", DIAL_MULTI, RD_ANY },
};

const struct radio_desc radio_desc_ic705 = {
    .name = "IC-705", .card_folder = BOARD_CARD_FOLDER, .civ_addr = 0xA4,
    .receivers = 1, .tx_rx = RD_MAIN, .tx_rx_sat = -1,
    .bands = bands, .n_bands = N(bands),
    .lcd_w = LCD_W, .lcd_h = LCD_H, .lcd_sure = RD_YES,
    .keys = keys, .n_keys = N(keys), .dials = dials, .n_dials = N(dials),
    .wifi = RD_YES, .lan = RD_NO, .bluetooth = RD_YES, .gps = RD_YES,
    .battery = RD_YES, .sharc = RD_YES, .usb_to_cpu = RD_YES,
};

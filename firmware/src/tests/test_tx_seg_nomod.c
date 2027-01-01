/* test_tx_seg.c without drivers/mod_in.c linked (Makefile): a program that
 * has tx_guard.c and no MOD Input setting, as most host tests are */
#define TX_SEG_NO_MOD_IN 1
#include "test_tx_seg.c"

/* A card app's low battery (#296): ShackBox's own warning at 6.9 V and
 * switch-off at 6.6 V (app/batt_low.h: ten readings in a row, never one taken
 * while transmitting), for every app at once in the kit's screen task. */
#ifndef KIT_BATT_H
#define KIT_BATT_H

/* once a second: @mv radio_vd_mv, @transmitting radio_tx.on. *@say: what to
 * tell the operator now, or untouched. 1, once: switch the radio off */
int kit_batt_second(int mv, int transmitting, const char **say);

#endif

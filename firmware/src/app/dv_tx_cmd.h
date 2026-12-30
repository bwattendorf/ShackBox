/* The DV modes' transmit settings on the console and the screen
 * (dv_tx_cmd.c); the settings themselves: modes/dv_tx.h */
#ifndef DV_TX_CMD_H
#define DV_TX_CMD_H

struct dv_tx_cfg;

/* a field's short name, "TG", "NAC", "to"; "" none */
const char *dv_tx_field_name(int f);
/* @mode's fields of @c, "TG 91, contact -, CC 1", into @out */
void dv_tx_line(const struct dv_tx_cfg *c, int mode, char *out, int size);
/* the console: "dvtx [unlock|lock dmr|ysf|p25|nxdn|m17]" */
int dmr_rpt_cmd(int argc, char **argv);
int dv_tx_cmd(int argc, char **argv);

#endif

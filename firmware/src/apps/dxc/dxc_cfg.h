/* The DX CLUSTER app's settings, in its own card file
 * \SHACKBOX\CONFIG\DXC.TXT (dxc_cfg.c): the telnet server the operator
 * types, the port, and the list's band/mode/continent filters and the
 * "needed only" switch. A plain KEY=VALUE text file, one a line; a line
 * the reader does not know, or a bad value, is left at its default, never
 * a crash. Nothing here connects or transmits.
 *
 * The parser and the writer are pure (no I/O): dxc_net.c reads and writes
 * the file through the kit's card helper (app/cfg_file.h) and tests/
 * test_dxc_cfg.c checks the text handling on the PC. */
#ifndef DXC_CFG_H
#define DXC_CFG_H

#define DXC_HOST_MAX 63                 /* fits wifi/tcp_stream.h TCP_STREAM_HOST_MAX */
#define DXC_PORT_DEF 7300               /* the usual DXSpider/AR-Cluster telnet port */

/* OFF by default: HOST empty means "no server typed", so nothing connects
 * until the operator sets one and presses CONNECT. */
struct dxc_cfg {
    char host[DXC_HOST_MAX + 1];        /* the cluster's host name, "" none */
    int port;                           /* 1..65535 */
    int band_i;                         /* the BAND filter's index (0 = all) */
    int mode_i;                         /* the MODE filter's index (0 = all) */
    int cont_i;                         /* the CONTINENT filter's index (0 = all) */
    int need;                           /* 1: show only the spots you still need */
    int spotme;                         /* 1: SPOT ME allowed (dxc_act.h); 0 unless the operator turns it on */
};

/* the defaults (HOST empty, PORT 7300, every filter off) */
void dxc_cfg_default(struct dxc_cfg *c);
/* read @text (@len bytes, not necessarily NUL-terminated) into @c; unknown
 * keys and bad values keep their default. Returns 1 if a HOST was read. */
int dxc_cfg_parse(const char *text, int len, struct dxc_cfg *c);
/* write @c as the file's text into @out (@cap bytes); returns the length
 * (not counting a NUL), 0 if it does not fit. */
int dxc_cfg_format(const struct dxc_cfg *c, char *out, int cap);
/* 1 if @host is a plausible host name (letters, digits, '.', '-', ':' for a
 * bracketless form is NOT allowed here; length 1..DXC_HOST_MAX): a guard on
 * what the operator typed before it is used or saved. */
int dxc_cfg_host_ok(const char *host);

#endif

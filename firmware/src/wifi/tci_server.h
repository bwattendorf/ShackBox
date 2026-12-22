/* The TCI server (tci_server.c): TCI (tci.h) on TCP port TCI_PORT, for at
 * most TCI_CLIENTS programs at once, receive only (it never transmits; a
 * client may tune and set the receive mode). It runs while TCI=ON in
 * WIFI.TXT, the network console (CONSOLE) is on, and a CONSOLE_PASSWORD is
 * set; netcon_poll serves it in the same sl_Select. The TCI protocol
 * carries no login of its own, so without a console password anyone on the
 * network could tune the radio and hear it: it stays closed until one is
 * set (web-audit M2). */
#ifndef TCI_SERVER_H
#define TCI_SERVER_H

#include <ti/drivers/net/wifi/simplelink.h>

#define TCI_CLIENTS 2

void tci_server_config(int on, int have_pass);  /* TCI=ON, a CONSOLE_PASSWORD set */
void tci_server_open(void);             /* the server socket, if on and not yet */
int tci_server_send(void);              /* 1 if output is left that the NWP would not take */
void tci_server_fds(SlFdSet_t *rd, int *nfds);
void tci_server_reads(SlFdSet_t *rd);   /* those sl_Select found; 0: all, without waiting */
void tci_server_stop(void);             /* the sockets closed */
void tci_server_lost(void);             /* the module stopped: its sockets are gone */
int tci_server_clients(void);           /* connected (any task: for the wifi command) */
int tci_server_listeners(void);         /* of them, taking the audio */
int tci_server_listening(void);

#endif

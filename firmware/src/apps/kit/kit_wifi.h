/* Wi-Fi in a card app: ShackBox's own Wi-Fi task and the module's driver
 * (wifi/wifi.c, wifi/nwp.c), joining the network ShackBox's WIFI.TXT names,
 * for an app that links KIT_WIFI_SRC (apps/pages.mk). The app then makes its
 * connections as a ShackBox page does (wifi/tcp_stream.h and the others it
 * lists in its own files).
 *
 * Nothing serves in an app: no web page, no command line on the network, no
 * TCI, whatever WIFI.TXT says of them. kit_wifi.c has empty stand-ins for
 * them and for the connections an app does not link, which its own files
 * replace (weak). WIFI.TXT is read, never written, and no name or password
 * of it is offered here.
 *
 * ShackBox stops the module before it starts an app and an app stops it
 * before it goes back, the supply left on, as between two starts of
 * ShackBox. */
#ifndef KIT_WIFI_H
#define KIT_WIFI_H

struct kit_net {
    int on;                             /* WLAN=ON in WIFI.TXT */
    int joined;                         /* on the network, with an address */
};

/* ShackBox's SET > WLAN Set > Root certificates (wifi/wifi_roots.h) */
struct kit_roots {
    int on;                             /* the row is ON */
    int there;                          /* and they are on the module */
    int err;                            /* its code when it did not take them, 0 none */
};

void kit_wifi_start(void);              /* app_def.start: the task */
void kit_wifi_card(void);               /* app_def.card_ready: WIFI.TXT read; then it joins */
void kit_wifi_leave(void);              /* app_def.leaving: stopped, 3 s at most */
void kit_wifi_off(void);                /* app_def.switching_off: stopped and off */
void kit_net_get(struct kit_net *out);  /* any task */
void kit_roots_get(struct kit_roots *out);      /* any task */
int kit_wifi_cmd(int argc, char **argv);        /* the console's "wifi": the state only */

#endif

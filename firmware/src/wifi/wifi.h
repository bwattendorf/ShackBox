/* Wi-Fi: the module joins a network as a station (wifi.c), and serves the
 * command line on TCP port 7050 (netcon.c).
 *
 * What the user set is in \IC-705\WIFI.TXT on the card, a text file to
 * edit on a PC as well:
 *
 *     WLAN=ON
 *     SSID=MyHome
 *     PASSWORD=secret
 *     CONSOLE=ON
 *     CONSOLE_PASSWORD=
 *     NAME=IC705
 *     POWER_SAVE=OFF
 *     SAVED_SSID=Cabin
 *     SAVED_PASSWORD=another
 *
 * SAVED_SSID and the SAVED_PASSWORD after it: a pair for each other network
 * the radio knows.
 * WLAN is ON or OFF, PASSWORD empty for an open network. CONSOLE (ON if
 * the line is missing) serves the command line on the network, asking
 * for CONSOLE_PASSWORD first unless it is empty. NAME (IC705 if missing)
 * is the radio's name on the network: NAME.local (mDNS) finds it.
 * POWER_SAVE (OFF if missing) lets the module sleep between the AP's
 * beacons: less current, but slower, and NAME.local is not found. The radio
 * rewrites the file when they are changed on it (SET > WLAN Set). The
 * Wi-Fi module's own flash is never written: no profile, no policy, no
 * role is saved there, so stock's Wi-Fi settings stay as they were. */
#ifndef WIFI_H
#define WIFI_H

#include <stdint.h>
#include "sd_paths.h"

#define WIFI_SSID_MAX   32
#define WIFI_PASS_MAX   63
#define WIFI_NAME_MAX   32
#define WIFI_NAME       "IC705"         /* NAME's default */
#define WIFI_SCAN_MAX   20
#define WIFI_NETS_MAX   8               /* networks saved (wifi_nets.h) */

enum wifi_state {
    WIFI_OFF,           /* switched off */
    WIFI_STARTING,      /* the module powering up */
    WIFI_NO_SSID,       /* on, no network chosen */
    WIFI_CONNECTING,    /* joining the network */
    WIFI_NO_IP,         /* joined, waiting for DHCP */
    WIFI_CONNECTED,     /* joined, with an address */
    WIFI_FAILED,        /* the module did not start; see msg */
};

struct wifi_net {                       /* a scan's network */
    char ssid[WIFI_SSID_MAX + 1];
    int8_t rssi;                        /* dBm */
    uint8_t secure;                     /* 1: needs a password */
    uint8_t channel;
};

/* what the Wi-Fi task shows; any task reads it (wifi_status) */
struct wifi_status {
    int on;                             /* the switch */
    enum wifi_state state;
    char ssid[WIFI_SSID_MAX + 1];       /* the network chosen */
    int have_pass;                      /* a password is set */
    int rssi;                           /* dBm while joined; 0 unknown */
    uint32_t ip, gateway, dns;          /* host order, 0: none */
    uint8_t mac[6];
    int have_mac;
    char version[40];                   /* the NWP's, once started */
    char msg[64];                       /* the last thing worth saying */
    int scanning;
    int scan_n;                         /* -1 no scan yet */
    struct wifi_net scan[WIFI_SCAN_MAX];
    int console_on;                     /* CONSOLE */
    int console_has_pass;               /* CONSOLE_PASSWORD set */
    char name[WIFI_NAME_MAX + 1];       /* NAME: NAME.local */
    int power_save;                     /* POWER_SAVE */
    int console_listening;              /* the server socket is open */
    uint32_t console_client;            /* the client's address, host order; 0 none */
    int tci_on;                         /* TCI (wifi/tci_server.h) */
    int tci_listening, tci_clients;
    uint32_t changes;                   /* counts every change: the page redraws on one */
};

void wifi_init(void);                   /* main: the task */
void wifi_status(struct wifi_status *s);        /* any task: a copy */
uint32_t wifi_address(int *on);         /* any task: ours (host order) while connected, else 0; *on the switch */

/* any task: asks; the Wi-Fi task does it, and the card gets the change */
void wifi_set_on(int on);
/* saved and joined. -1, nothing changed: WIFI_NETS_MAX others are saved
 * already, or a character WIFI.TXT can not carry */
int wifi_set_network(const char *ssid, const char *pass);
/* the networks saved. When the one chosen is not there, or lets the radio
 * in no more, the strongest saved one heard is joined (wifi.c roam) */
int wifi_saved(int i, char *ssid, int *have_pass);      /* the @i-th's name (WIFI_SSID_MAX + 1); 0 past the last */
int wifi_saved_pass(const char *ssid, char *pass);      /* its password (WIFI_PASS_MAX + 1), for its own edit field only; 0 not saved */
int wifi_save(const char *ssid, const char *pass);      /* saved or changed, not joined unless it is the one chosen; -1 as above */
int wifi_join_saved(const char *ssid);                  /* 0 not saved */
void wifi_forget(const char *ssid);
void wifi_scan(void);
int wifi_scanning(void);                /* a scan asked for or under way */
int wifi_scan_possible(void);           /* the module running or starting */
void wifi_set_console(int on, const char *pass);    /* pass 0: kept */
void wifi_set_power_save(int on);
void wifi_set_tci(int on);

/* the remote task, the card's owner */
void wifi_file_load(void);              /* once the card is open */
void wifi_file_poll(void);              /* a change on the radio into the file */

/* any task: SET > Power Save (app/sleep.h). @on 1: the module stopped
 * while the radio sleeps, as if switched off, but the switch (cfg.on,
 * wifi_status's on) and WIFI.TXT stay as they are; 0: back as the switch
 * says (it joins again). */
void wifi_nap(int on);
int wifi_clients(void);                 /* any task: 1 a network console or TCI client is in */

void wifi_off_wait(uint32_t ms);        /* switching off: the module stopped, as stock */
void wifi_leave_wait(uint32_t ms);      /* "boot", "restart": stopped, left powered; to an
                                         * app and back (remote_to_program): left joined (nwp_note.h) */

/* @n (WIFI_RANDOM_MAX at most) bytes from the module's true random number
 * generator into @out, for a key: asked of the Wi-Fi task and waited for,
 * @ms at most (any task but that one, one at a time). Wi-Fi on: the running
 * module gives them, joined or not. Wi-Fi OFF: the module is started for
 * this alone and switched off again; it is asked for no network, no scan
 * and no name, and what stock's settings may have told it to do at its
 * start is stopped as the first thing (it can not be stopped sooner).
 * A module that will not start is tried three times (start()), 40 s in
 * all; one that is well answers in 1 to 2 s. Never anything but the
 * module's own bytes: any other end is not 0 and @out all zeros. */
enum {
    WIFI_RANDOM_OK,
    WIFI_RANDOM_NO_MODULE,              /* it did not start (or the radio goes off) */
    WIFI_RANDOM_NO_ANSWER,              /* it gave no bytes, or too few */
    WIFI_RANDOM_LATE                    /* nothing in @ms, or asked by two tasks */
};
#define WIFI_RANDOM_MAX 64
#define WIFI_RANDOM_MS  45000
int wifi_random(uint8_t *out, int n, uint32_t ms);

/* the console's "wifi" (ui_cmd.c) */
void wifi_say_status(void);

#endif

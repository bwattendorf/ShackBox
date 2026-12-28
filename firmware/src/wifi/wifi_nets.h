/* The Wi-Fi networks the radio knows: names and passwords, WIFI_NETS_MAX
 * of them (wifi_nets.c). Pure: no RTOS, no card, no module; wifi.c keeps
 * the list, reads and writes it in WIFI.TXT, and joins the strongest one
 * heard when the one chosen is not there. tests/test_wifi_nets.c.
 *
 * Nothing here logs: a password never leaves by a line. */
#ifndef WIFI_NETS_H
#define WIFI_NETS_H

#include "wifi.h"

struct wifi_nets {
    int n;
    struct { char ssid[WIFI_SSID_MAX + 1], pass[WIFI_PASS_MAX + 1]; } net[WIFI_NETS_MAX];
};

/* a name or password WIFI.TXT can carry: @max characters at most, none of
 * them a control character (a line's end in a name would be a line of the
 * file); an empty name is none */
int wnets_name_ok(const char *ssid);
int wnets_pass_ok(const char *pass);
int wnets_find(const struct wifi_nets *l, const char *ssid);    /* -1 not saved */
/* saved, or its password changed: its place, -1 the list is full or it
 * can not be saved */
int wnets_put(struct wifi_nets *l, const char *ssid, const char *pass);
int wnets_forget(struct wifi_nets *l, const char *ssid);        /* 1 it was there; its bytes wiped */
/* the saved network to join among @scan's (strongest first), never
 * @but: its place, -1 none. One saved with a password is not joined where
 * its name is on an open network, nor the other way round */
int wnets_pick(const struct wifi_nets *l, const struct wifi_net *scan, int scan_n, const char *but);

/* WIFI.TXT: SAVED_SSID= and the SAVED_PASSWORD= after it, a pair a network;
 * 1 if @line (no line end) was one of these */
int wnets_line(struct wifi_nets *l, const char *line);
/* the pairs but @but's (it is SSID= and PASSWORD=): the length, NUL after
 * it; -1 it does not fit in @size */
int wnets_write(const struct wifi_nets *l, const char *but, char *out, int size);
#define WNETS_TEXT_MAX (WIFI_NETS_MAX * (WIFI_SSID_MAX + WIFI_PASS_MAX + 31) + 1)

#endif

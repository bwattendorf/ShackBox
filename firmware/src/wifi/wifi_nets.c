/* The Wi-Fi networks the radio knows: see wifi_nets.h */
#include "lib.h"
#include "wifi_nets.h"

static int text_ok(const char *s, int max)
{
    int n = 0;

    for (; s[n]; n++)
        if ((unsigned char)s[n] < 0x20 || s[n] == 0x7F || n >= max)
            return 0;
    return 1;
}

int wnets_name_ok(const char *ssid)
{
    return ssid && ssid[0] && text_ok(ssid, WIFI_SSID_MAX);
}

int wnets_pass_ok(const char *pass)
{
    return pass && text_ok(pass, WIFI_PASS_MAX);
}

int wnets_find(const struct wifi_nets *l, const char *ssid)
{
    for (int i = 0; ssid && ssid[0] && i < l->n; i++)
        if (!strcmp(l->net[i].ssid, ssid))
            return i;
    return -1;
}

int wnets_put(struct wifi_nets *l, const char *ssid, const char *pass)
{
    char name[WIFI_SSID_MAX + 1] = "", word[WIFI_PASS_MAX + 1] = "";
    int i = wnets_find(l, ssid);

    if (!wnets_name_ok(ssid) || !wnets_pass_ok(pass) || (i < 0 && l->n >= WIFI_NETS_MAX))
        return -1;
    if (i < 0)
        i = l->n++;
    memcpy(name, ssid, strlen(ssid));   /* first: they may be the list's own */
    memcpy(word, pass, strlen(pass));
    memcpy(l->net[i].ssid, name, sizeof name);
    memcpy(l->net[i].pass, word, sizeof word);
    memset(word, 0, sizeof word);
    return i;
}

int wnets_forget(struct wifi_nets *l, const char *ssid)
{
    int i = wnets_find(l, ssid);

    if (i < 0)
        return 0;                       /* (@ssid may be the list's own: not used from here) */
    for (; i < l->n - 1; i++)
        l->net[i] = l->net[i + 1];
    memset(&l->net[--l->n], 0, sizeof l->net[0]);
    return 1;
}

int wnets_pick(const struct wifi_nets *l, const struct wifi_net *scan, int scan_n, const char *but)
{
    int best = -1, rssi = 0;

    for (int k = 0; k < scan_n; k++) {
        int i = wnets_find(l, scan[k].ssid);

        if (i < 0 || (but && !strcmp(but, scan[k].ssid)) || (l->net[i].pass[0] != 0) != (scan[k].secure != 0))
            continue;
        if (best < 0 || scan[k].rssi > rssi) {
            best = i;
            rssi = scan[k].rssi;
        }
    }
    return best;
}

/* what follows @key in @line, 0 it is another line */
static const char *after(const char *line, const char *key)
{
    unsigned n = strlen(key);

    return strncmp(line, key, n) ? 0 : line + n;
}

int wnets_line(struct wifi_nets *l, const char *line)
{
    const char *v;

    if ((v = after(line, "SAVED_SSID="))) {
        wnets_put(l, v, "");
        return 1;
    }
    if ((v = after(line, "SAVED_PASSWORD="))) {
        /* the pair's name is the last one read, still without one */
        if (l->n && !l->net[l->n - 1].pass[0] && wnets_pass_ok(v))
            memcpy(l->net[l->n - 1].pass, v, strlen(v) + 1);
        return 1;
    }
    return 0;
}

int wnets_write(const struct wifi_nets *l, const char *but, char *out, int size)
{
    int n = 0;

    if (size < 1)
        return -1;
    out[0] = 0;
    for (int i = 0; i < l->n; i++) {
        if (but && !strcmp(but, l->net[i].ssid))
            continue;
        if (n < size)
            n += format(out + n, size - n, "SAVED_SSID=%s\r\nSAVED_PASSWORD=%s\r\n", l->net[i].ssid, l->net[i].pass);
        if (n >= size)
            return -1;
    }
    return n;
}

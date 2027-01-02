/* Wi-Fi as a station (wifi.h): the Wi-Fi task, which alone drives the
 * module through the SimpleLink host driver (nwp.c), and WIFI.TXT.
 *
 * Starting: the module powered as stock does it, sl_Start, then the
 * NWP's settings made non-persistent (SL_DEVICE_GENERAL_PERSISTENT 0) so
 * that nothing done here reaches its flash, but for the public root
 * certificates when SET > WLAN Set > Root certificates is ON (wifi_roots.h;
 * OFF by default). No connection policy or
 * profile is set: joining is sl_WlanConnect with what WIFI.TXT holds,
 * again 10 s after the network is lost. DHCP is the NWP's own (its
 * default). The NWP's role (station or access point) is stock's, kept
 * in its flash; a module left as an access point is reported, not
 * changed.
 *
 * The SimpleLink events come in this task too, from inside the driver
 * (nwp_sync_wait, nwp_poll): they only note what happened. The network
 * command line's sockets (netcon.c) are driven from this task as well. */
#define LOG_TAG "wifi"
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "netcon.h"
#include "web.h"
#include "udp_peer.h"
#include "udp_bcast.h"
#include "udp_ntp.h"
#include "udp_psk.h"
#include "tcp_client.h"
#include "tcp_stream.h"
#include "wifi_roots.h"
#include "tci.h"
#include "tci_server.h"
#include "nwp.h"
#include "nwp_note.h"
#include "heap_room.h"
#include "wifi.h"
#include "wifi_nets.h"
#include "settings.h"
#include <ti/drivers/net/wifi/simplelink.h>

#define RETRY_MS        10000           /* joining again after a loss or a failure */
#define START_AGAIN_MS  30000           /* a module that did not start, off this long, is started again; */
#define START_AGAIN_MAX 5               /* ... each time as long again, to 5 times (150 s) */
#define RSSI_MS         2000
#define JOIN_MS         20000           /* joining this long with no word: not there (another saved one is looked for) */
#define JOIN_TRIES      2               /* heard, and not let in this often: another saved one */
#define FILE_DATE       0x5B87          /* as SETTINGS.BIN's: no clock for files yet */

static struct wifi_status st = { .scan_n = -1 };

/* what WIFI.TXT says, and the requests */
static struct {
    int loaded;                         /* the card was read (or there is none) */
    int on;
    char ssid[WIFI_SSID_MAX + 1];
    char pass[WIFI_PASS_MAX + 1];
    int console;
    char console_pass[WIFI_PASS_MAX + 1];
    char name[WIFI_NAME_MAX + 1];
    int power_save;
    int tci;                            /* TCI=ON; it opens only with a console password (web-audit M2) */
} cfg = { .console = 1, .name = WIFI_NAME };
static struct wifi_nets nets;           /* the networks saved, the one chosen among them */
static volatile int file_dirty;         /* cfg changed on the radio: to the card */
static volatile int connect_asked, scan_asked;
static volatile int off_asked;          /* 1: off for good (switching off); 2: the same,
                                         * the module left powered (restart); 3: left
                                         * running and joined (to an app and back) */
static volatile int napping;            /* 1: off while the radio sleeps (wifi_nap) */

/* the task's own */
static int running;                     /* sl_Start done */
static int ps_set = -1;                 /* the power policy the module has; -1 TI's own */
static int restart_needed;              /* a fatal event: stop and start again */
static uint32_t lost_at;                /* when to join again: 0 not waiting */
static uint32_t failed_at, fails;       /* the module did not start: when (0: nothing to wait for), how often running */
static uint32_t rssi_at, check_at;
static void roam(void);
static void check_address(void);
static uint32_t join_at;                /* the last join asked of the module */
static int join_tries;                  /* ... how many for this network without an address */
static int rx_stat_on;
/* wifi_random()'s: asked by another task, answered by this one */
enum { RND_IDLE, RND_ASKED, RND_AT_WORK, RND_DONE, RND_GIVEN_UP };
static volatile int rnd_state, rnd_n, rnd_result;
static uint8_t rnd_buf[WIFI_RANDOM_MAX];
static int con_listening;               /* the network console as last shown */
static uint32_t con_client;

static uint32_t now_ms(void)
{
    return xTaskGetTickCount() * portTICK_PERIOD_MS;
}

static void changed(void)
{
    st.changes++;
}

static void say_msg(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say_msg(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    taskENTER_CRITICAL();
    vformat(st.msg, sizeof st.msg, fmt, ap);
    changed();
    taskEXIT_CRITICAL();
    va_end(ap);
    LOGI("%s", st.msg);
}

/* the same with a network's name in it, between @before and @after: on
 * the screen as it is, in the log only its first character and length
 * (log_mask_name): the log goes off the radio (LOG.TXT, "get") */
static void say_net(const char *before, const char *ssid, const char *after)
{
    char masked[LOG_MASKED_MAX];

    taskENTER_CRITICAL();
    format(st.msg, sizeof st.msg, "%s%s%s", before, ssid, after);
    changed();
    taskEXIT_CRITICAL();
    LOGI("%s%s%s", before, log_mask_name(masked, sizeof masked, ssid), after);
}

static void set_state(enum wifi_state s)
{
    taskENTER_CRITICAL();
    st.state = s;
    if (s != WIFI_CONNECTED)
        st.ip = st.gateway = st.dns = 0;
    if (s != WIFI_CONNECTED && s != WIFI_NO_IP)
        st.rssi = 0;
    changed();
    taskEXIT_CRITICAL();
}

static void copy_ssid(char *to, const uint8_t *from, int n)
{
    if (n > WIFI_SSID_MAX)
        n = WIFI_SSID_MAX;
    memcpy(to, from, n);
    to[n] = 0;
}

/* ------------------------------------------------------------ the events */

void wifi_wlan_event(SlWlanEvent_t *e)
{
    if (!e)
        return;
    switch (e->Id) {
    case SL_WLAN_EVENT_CONNECT:
        taskENTER_CRITICAL();
        copy_ssid(st.ssid, e->Data.Connect.SsidName, e->Data.Connect.SsidLen);
        taskEXIT_CRITICAL();
        set_state(WIFI_NO_IP);
        lost_at = 0;
        say_net("joined ", st.ssid, "");
        break;
    case SL_WLAN_EVENT_DISCONNECT:
        if (st.state == WIFI_OFF)
            break;
        set_state(cfg.ssid[0] ? WIFI_CONNECTING : WIFI_NO_SSID);
        if (e->Data.Disconnect.ReasonCode != SL_WLAN_DISCONNECT_USER_INITIATED) {
            say_msg("not joined (reason %d), again in 10 s", e->Data.Disconnect.ReasonCode);
            lost_at = now_ms();
        }
        rx_stat_on = 0;
        break;
    default:
        LOGD("WLAN event %lu", (unsigned long)e->Id);
        break;
    }
}

void wifi_netapp_event(SlNetAppEvent_t *e)
{
    if (!e)
        return;
    switch (e->Id) {
    case SL_NETAPP_EVENT_IPV4_ACQUIRED:
        join_tries = 0;
        set_state(WIFI_CONNECTED);
        taskENTER_CRITICAL();
        st.ip = e->Data.IpAcquiredV4.Ip;
        st.gateway = e->Data.IpAcquiredV4.Gateway;
        st.dns = e->Data.IpAcquiredV4.Dns;
        changed();
        taskEXIT_CRITICAL();
        say_msg("address %lu.%lu.%lu.%lu", st.ip >> 24 & 255, st.ip >> 16 & 255,
                st.ip >> 8 & 255, st.ip & 255);
        break;
    case SL_NETAPP_EVENT_IPV4_LOST:
    case SL_NETAPP_EVENT_DHCP_IPV4_ACQUIRE_TIMEOUT:
        if (st.state == WIFI_CONNECTED)
            set_state(WIFI_NO_IP);
        say_msg("no address from DHCP");
        break;
    default:
        LOGD("NetApp event %lu", (unsigned long)e->Id);
        break;
    }
}

void wifi_device_event(SlDeviceEvent_t *e)
{
    if (e)
        LOGI("device event %lu", (unsigned long)e->Id);
}

void wifi_sock_event(SlSockEvent_t *e)
{
    (void)e;
}

static void sync_log(const struct nwp_sync *s)
{
    char t[2 * sizeof s->head + 1] = "", e[2 * sizeof s->seen + 1];

    for (unsigned i = 0; i < sizeof s->head && i < s->bytes; i++)
        format(t + 2 * i, 3, "%02x", s->head[i]);
    for (unsigned i = 0; i < sizeof s->seen; i++)
        format(e + 2 * i, 3, "%02x", s->seen[i]);
    LOGI("sync: at %lu ms %s .. %s, %lu reads %lu ms, pause %lu ms", (unsigned long)s->start, t, e,
         (unsigned long)s->reads, (unsigned long)(s->last - s->start), (unsigned long)s->gap);
}

void wifi_fatal_event(SlDeviceFatal_t *e)
{
    say_msg("module error %lu: restarting it", e ? (unsigned long)e->Id : 0ul);
    if (e && e->Id == SL_DEVICE_EVENT_FATAL_SYNC_LOSS)
        for (int older = 1; older >= 0; older--)
            sync_log(nwp_sync(older));
    restart_needed = 1;
}

/* ------------------------------------------------------------ the task */

/* To an app, or back from one: every connection closed, the module left
 * joined. 0 if it is not joined, or busy: stopped as ever */
static int pass_on(void)
{
    if (st.state != WIFI_CONNECTED || st.scanning || restart_needed)
        return 0;
    netcon_stop();                      /* the client hears the last words */
    netcon_poll(0);                     /* as if the network were gone: each closes its own */
    udp_peer_poll(0);
    udp_bcast_poll(0);
    udp_psk_poll(0);
    udp_ntp_poll(0);
    tcp_client_poll(0);
    tcp_stream_poll(0);
    if (rx_stat_on)
        sl_WlanRxStatStop();
    if (!nwp_pass_on())
        return 0;
    LOGI("still joined, for the next program");
    return 1;
}

/* @keep_power: the module stopped but left powered, for a program that
 * starts right after (restart): powered again within a second or two of
 * going off, it failed its calibration [radio, 2026-12-13]; the next
 * program's nwp_power(1) resets it */
static void stop(int keep_power)
{
    if (running && off_asked == 3 && pass_on())
        running = 0;
    if (running) {
        netcon_stop();                  /* the client hears the last words */
        sl_Stop(200);
        running = 0;
    }
    netcon_lost();
    udp_peer_lost();
    udp_bcast_lost();
    udp_psk_lost();
    udp_ntp_lost();
    tcp_client_lost();
    tcp_stream_lost();
    wifi_roots_lost();
    if (!keep_power)
        nwp_power(0);
    rx_stat_on = 0;
    lost_at = 0;
    failed_at = fails = 0;
    set_state(WIFI_OFF);
}

static void join(void)
{
    SlWlanSecParams_t sp;
    char ssid[WIFI_SSID_MAX + 1], pass[WIFI_PASS_MAX + 1];
    int r;

    taskENTER_CRITICAL();
    memcpy(ssid, cfg.ssid, sizeof ssid);
    memcpy(pass, cfg.pass, sizeof pass);
    taskEXIT_CRITICAL();
    lost_at = 0;
    if (st.state == WIFI_NO_IP || st.state == WIFI_CONNECTED)
        sl_WlanDisconnect();            /* another network was asked for */
    taskENTER_CRITICAL();
    memcpy(st.ssid, ssid, sizeof ssid);
    st.have_pass = pass[0] != 0;
    taskEXIT_CRITICAL();
    if (!ssid[0]) {
        set_state(WIFI_NO_SSID);
        return;
    }
    sp.Type = pass[0] ? SL_WLAN_SEC_TYPE_WPA_WPA2 : SL_WLAN_SEC_TYPE_OPEN;
    sp.Key = (_i8 *)pass;
    sp.KeyLen = (_u8)strlen(pass);
    join_at = now_ms();
    join_tries++;
    set_state(WIFI_CONNECTING);
    r = sl_WlanConnect((const _i8 *)ssid, (_i16)strlen(ssid), 0, pass[0] ? &sp : 0, 0);
    if (r < 0) {
        char tail[40];

        format(tail, sizeof tail, " (%d), again in 10 s", r);
        say_net("could not ask to join ", ssid, tail);
        lost_at = now_ms();
    } else {
        say_net("joining ", ssid, "");
    }
}

/* the module came from the program before, joined: is it still, and to the
 * network asked for? 0 if not (join as ever). What happened to the network
 * meanwhile comes as events, as at any other time */
static int still_joined(void)
{
    SlWlanConnStatusParam_t c;
    _u16 len = sizeof c;
    const SlWlanEventConnect_t *to = &c.ConnectionInfo.StaConnect;

    memset(&c, 0, sizeof c);
    if (sl_WlanGet(SL_WLAN_CONNECTION_INFO, 0, &len, (_u8 *)&c) < 0 || c.ConnStatus != SL_WLAN_CONNECTED_STA)
        return 0;
    if (!cfg.ssid[0] || to->SsidLen != strlen(cfg.ssid) || memcmp(to->SsidName, cfg.ssid, to->SsidLen)) {
        sl_WlanDisconnect();
        return 0;
    }
    taskENTER_CRITICAL();
    memcpy(st.ssid, cfg.ssid, sizeof st.ssid);
    st.have_pass = cfg.pass[0] != 0;
    taskEXIT_CRITICAL();
    lost_at = 0;
    join_at = now_ms();
    set_state(WIFI_NO_IP);
    say_net("still joined to ", st.ssid, "");
    check_address();
    return 1;
}

/* 802.11 power save (POWER_SAVE), off unless asked for. Asleep between
 * the AP's beacons, the module misses mDNS queries (NAME.local is not
 * found) and takes what is sent to it two to three times as slowly; awake
 * it draws more current. Not persistent, as everything here. */
static void set_power_save(int on)
{
    int r = sl_WlanPolicySet(SL_WLAN_POLICY_PM,
                             on ? SL_WLAN_NORMAL_POLICY : SL_WLAN_ALWAYS_ON_POLICY, NULL, 0);

    if (r < 0)
        LOGW("power save %s: %d", on ? "on" : "off", r);
    ps_set = on;                        /* not again and again if it failed */
}

/* NAME.local: the NWP's own mDNS answers for its device name (the URN,
 * TI's default "mysimplelink"); not persistent, as everything here */
static void name_on_network(void)
{
    char name[WIFI_NAME_MAX + 1];
    int r;

    taskENTER_CRITICAL();
    memcpy(name, cfg.name, sizeof name);
    taskEXIT_CRITICAL();
    r = sl_NetAppSet(SL_NETAPP_DEVICE_ID, SL_NETAPP_DEVICE_URN, (_u8)strlen(name), (_u8 *)name);
    if (r < 0)
        LOGW("device name %s: %d", name, r);
    r = sl_NetAppStart(SL_NETAPP_MDNS_ID);
    if (r < 0 && r != SL_ERROR_NET_APP_MDNS_ALREADY_STARTED)
        LOGW("mDNS: %d", r);
}

/* the module started for its random numbers alone, Wi-Fi OFF: what stock's
 * settings in it may do by themselves (join a saved network, look for
 * networks) is stopped; for this start only (not persistent) */
static void stay_quiet(void)
{
    _u32 none = 0;

    sl_WlanPolicySet(SL_WLAN_POLICY_CONNECTION, SL_WLAN_CONNECTION_POLICY(0, 0, 0, 0), NULL, 0);
    sl_WlanPolicySet(SL_WLAN_POLICY_SCAN, SL_WLAN_DISABLE_SCAN, (_u8 *)&none, sizeof none);
    sl_WlanDisconnect();                /* an error when it was in none: all right */
}

/* @quiet: for its random numbers alone (random_serve): no network, no name */
static void start(int quiet)
{
    SlDeviceVersion_t v;
    _u8 opt8, persistent = 0;
    _u16 opt, len;
    int role, kept = 0;

    set_state(WIFI_STARTING);
    for (int tries = 0;; tries++) {
        if (!tries && !quiet && (kept = nwp_take_over())) {
            role = ROLE_STA;            /* no other is handed on */
            break;
        }
        nwp_power(1);
        role = nwp_start(NWP_START_MS); /* bounded: a silent module is an error, not a hang */
        if (role >= 0)
            break;
        sl_Stop(0);                     /* the driver's state too: else "already started" */
        nwp_power(0);
        if (tries == 2 || off_asked) {
            set_state(WIFI_FAILED);
            if (off_asked && !quiet)    /* a program starts or the radio goes off: the next one starts it */
                return;
            /* not for good: opening and leaving apps restarts the module
             * each time, and one that failed then is well after a rest */
            if (!quiet) {
                failed_at = now_ms() | 1;
                fails += fails < START_AGAIN_MAX;
            }
            if (role == NWP_START_TIMEOUT)
                say_msg("the module does not answer: tried again in a while");
            else
                say_msg("the module did not start (%d): tried again in a while", role);
            LOGE("Wi-Fi: the module did not start (%d); again in %u s", role, (unsigned)(fails * START_AGAIN_MS / 1000));
            return;
        }
        /* off too short a time before (see stop): off a while, again. A
         * calibration that failed can be followed by another failure
         * (-4110 seen after quick restarts of APP.BIN): three tries, off
         * 3 s then 6 s */
        LOGW("the module did not start (%d): off %d s, then again", role, 3 * (tries + 1));
        for (int k = 0; k < 60 * (tries + 1) && !off_asked; k++)
            vTaskDelay(pdMS_TO_TICKS(50));
        if (off_asked) {                /* not started again only to be stopped */
            set_state(WIFI_FAILED);
            return;
        }
    }
    running = 1;
    restart_needed = 0;
    failed_at = fails = 0;
    /* first of all: nothing from here on into the module's flash */
    if (sl_DeviceSet(SL_DEVICE_GENERAL, SL_DEVICE_GENERAL_PERSISTENT, 1, &persistent) < 0)
        LOGW("could not make the settings non-persistent");
    if (quiet) {
        stay_quiet();
        return;
    }
    ps_set = -1;                        /* the task sets POWER_SAVE */
    /* every event to us: a mask left in the NWP's flash would hide the
     * joining's (cleared until the next start only: not persistent) */
    for (_u8 c = SL_DEVICE_EVENT_CLASS_DEVICE; c <= SL_DEVICE_EVENT_CLASS_NETUTIL; c++) {
        _u32 mask = 0;

        if (sl_DeviceEventMaskGet(c, &mask) >= 0 && mask) {
            LOGI("event class %d was masked: %08lx", c, (unsigned long)mask);
            sl_DeviceEventMaskSet(c, 0);
        }
    }
    opt8 = SL_DEVICE_GENERAL_VERSION;
    len = sizeof v;
    memset(&v, 0, sizeof v);
    if (sl_DeviceGet(SL_DEVICE_GENERAL, &opt8, &len, (_u8 *)&v) >= 0) {
        taskENTER_CRITICAL();
        format(st.version, sizeof st.version, "NWP %d.%d.%d.%d, chip %lx",
               v.NwpVersion[0], v.NwpVersion[1], v.NwpVersion[2], v.NwpVersion[3],
               (unsigned long)v.ChipId);
        taskEXIT_CRITICAL();
    }
    opt = 0;
    len = 6;
    if (sl_NetCfgGet(SL_NETCFG_MAC_ADDRESS_GET, &opt, &len, st.mac) >= 0)
        st.have_mac = 1;
    LOGI("started as role %d; %s", role, st.version);
    if (role != ROLE_STA) {
        set_state(WIFI_FAILED);
        say_msg("the module is an access point (stock's WLAN Set): not changed");
        return;
    }
    name_on_network();
    if (kept && still_joined())
        return;
    if (!cfg.ssid[0] && nets.n)
        roam();                         /* none chosen: the strongest saved one heard */
    else
        join();
}

/* joining, and no word for a while: does the NWP have an address all the
 * same? (if an event was lost) */
static void check_address(void)
{
    SlNetCfgIpV4Args_t a;
    SlWlanConnStatusParam_t c;
    _u16 len = sizeof c, dhcp = 0;

    memset(&c, 0, sizeof c);
    if (sl_WlanGet(SL_WLAN_CONNECTION_INFO, 0, &len, (_u8 *)&c) >= 0)
        LOGD("the NWP says: connection %u, security %u", c.ConnStatus, c.SecType);
    len = sizeof a;
    memset(&a, 0, sizeof a);
    if (sl_NetCfgGet(SL_NETCFG_IPV4_STA_ADDR_MODE, &dhcp, &len, (_u8 *)&a) < 0 || !a.Ip)
        return;
    join_tries = 0;
    LOGI("its address, with no event: %lu.%lu.%lu.%lu", a.Ip >> 24 & 255, a.Ip >> 16 & 255,
         a.Ip >> 8 & 255, a.Ip & 255);
    set_state(WIFI_CONNECTED);
    taskENTER_CRITICAL();
    st.ip = a.Ip;
    st.gateway = a.IpGateway;
    st.dns = a.IpDnsServer;
    changed();
    taskEXIT_CRITICAL();
}

static void read_rssi(void)
{
    SlWlanGetRxStatResponse_t s;

    if (!rx_stat_on) {
        if (sl_WlanRxStatStart() < 0)
            return;
        rx_stat_on = 1;
        return;                         /* nothing collected yet */
    }
    memset(&s, 0, sizeof s);
    if (sl_WlanRxStatGet(&s, 0) >= 0 && s.AvarageMgMntRssi) {
        taskENTER_CRITICAL();
        st.rssi = s.AvarageMgMntRssi;
        changed();
        taskEXIT_CRITICAL();
    }
}

static void scan(void)
{
    static SlWlanNetworkEntry_t e[WIFI_SCAN_MAX];
    struct wifi_net *out = st.scan;
    int n = -1;

    taskENTER_CRITICAL();
    st.scanning = 1;
    changed();
    taskEXIT_CRITICAL();
    /* the first ask starts a scan and says EAGAIN: asked again every
     * 250 ms, the list comes as soon as the NWP has it (some seconds) */
    for (int tries = 0; tries < 32; tries++) {
        n = sl_WlanGetNetworkList(0, WIFI_SCAN_MAX, e);
        if (n != SL_ERROR_WLAN_GET_NETWORK_LIST_EAGAIN)
            break;
        for (uint32_t t0 = now_ms(); now_ms() - t0 < 250;) {       /* the NWP scans */
            nwp_poll();
            vTaskDelay(pdMS_TO_TICKS(20));
        }
    }
    taskENTER_CRITICAL();
    st.scanning = 0;
    st.scan_n = 0;
    /* each name once, the strongest; the strongest first */
    for (int i = 0; i < n; i++) {
        struct wifi_net w;
        int j;

        if (!e[i].SsidLen || !e[i].Ssid[0])
            continue;                   /* a hidden network */
        {
            char ssid[WIFI_SSID_MAX + 1], masked[LOG_MASKED_MAX];
            unsigned sec = (uint16_t)e[i].SecurityInfo;

            copy_ssid(ssid, e[i].Ssid, e[i].SsidLen);
            /* wlan.h's SL_WLAN_SCAN_RESULT_*: type 0 open, 1 WEP, 2 WPA,
             * 4 WPA2, 5 WPA3, 6 WPA/WPA2; keys 0 PSK256, 1 802.1X, 2 PSK,
             * 3 SAE; ciphers 4 TKIP, 8 CCMP. The neighbours' names masked
             * too: together they say where the radio is. */
            LOGD("scan: %s ch %d %d dBm: type %u, keys %u, group %u, pairwise %u, PMF %u/%u",
                 log_mask_name(masked, sizeof masked, ssid), e[i].Channel, e[i].Rssi, sec >> 8 & 7, sec >> 11 & 3, sec & 15,
                 sec >> 4 & 15, sec >> 14 & 1, sec >> 15 & 1);
        }
        copy_ssid(w.ssid, e[i].Ssid, e[i].SsidLen);
        w.rssi = e[i].Rssi;
        w.secure = SL_WLAN_SCAN_RESULT_SEC_TYPE_BITMAP(e[i].SecurityInfo) != 0;
        w.channel = e[i].Channel;
        for (j = 0; j < st.scan_n && strcmp(out[j].ssid, w.ssid); j++)
            ;
        if (j < st.scan_n) {
            if (w.rssi <= out[j].rssi)
                continue;
            memmove(out + j, out + j + 1, (st.scan_n - j - 1) * sizeof *out);
            st.scan_n--;
        }
        for (j = st.scan_n; j > 0 && out[j - 1].rssi < w.rssi; j--)
            out[j] = out[j - 1];
        out[j] = w;
        st.scan_n++;
    }
    changed();
    taskEXIT_CRITICAL();
    if (n < 0)
        say_msg("scan failed (%d)", n);
    else
        LOGI("scan: %d networks", st.scan_n);
}

/* the network chosen, @ssid with @pass (the caller holds the lock) */
static void choose(const char *ssid, const char *pass)
{
    format(cfg.ssid, sizeof cfg.ssid, "%s", ssid);
    format(cfg.pass, sizeof cfg.pass, "%s", pass);
    log_secret(0, cfg.pass);            /* never into the log (log.h) */
    log_secret(LOG_SECRET_SSID, cfg.ssid);
    join_tries = 0;
    file_dirty = 1;
}

/* the network chosen is lost, or does not answer: with others saved, a
 * scan, and the strongest of them heard is chosen, unless the one chosen
 * is heard too and has not refused JOIN_TRIES times; then the join */
static void roam(void)
{
    char ssid[WIFI_SSID_MAX + 1];
    int others, heard = 0, i;

    taskENTER_CRITICAL();
    memcpy(ssid, cfg.ssid, sizeof ssid);
    others = nets.n > (wnets_find(&nets, ssid) >= 0);
    taskEXIT_CRITICAL();
    lost_at = 0;
    if (others) {
        if (st.state == WIFI_CONNECTING)
            sl_WlanDisconnect();        /* the module stops looking for it, and scans */
        scan();
        taskENTER_CRITICAL();
        for (i = 0; i < st.scan_n; i++)
            heard |= ssid[0] && !strcmp(st.scan[i].ssid, ssid);
        i = heard && join_tries < JOIN_TRIES ? -1 : wnets_pick(&nets, st.scan, st.scan_n, ssid);
        if (connect_asked)              /* the operator chose one meanwhile: that one */
            i = -1;
        if (i >= 0)
            choose(nets.net[i].ssid, nets.net[i].pass);
        taskEXIT_CRITICAL();
        if (i >= 0)
            say_net(heard ? "not let in by " : "not heard: ", ssid, "; another saved network");
    }
    join();
    if (others && !cfg.ssid[0])
        lost_at = now_ms();             /* none chosen and none heard: looked for again */
}

/* wifi_random()'s bytes. The module as it runs; else started for them and
 * off again, without a network (Wi-Fi OFF stays OFF: WIFI.TXT and cfg.on
 * are as they were) */
static void random_serve(void)
{
    int mine = 0, r = WIFI_RANDOM_NO_MODULE, n;

    taskENTER_CRITICAL();
    n = rnd_state == RND_ASKED ? rnd_n : 0;
    if (n)
        rnd_state = RND_AT_WORK;
    taskEXIT_CRITICAL();
    if (!n)
        return;
    if (!running && !off_asked && !napping) {
        mine = 1;
        start(1);
    }
    if (running)
        r = nwp_random(rnd_buf, n) ? WIFI_RANDOM_NO_ANSWER : WIFI_RANDOM_OK;
    if (mine) {
        stop(off_asked >= 2);
        restart_needed = 0;
    }
    taskENTER_CRITICAL();
    if (rnd_state == RND_GIVEN_UP) {    /* nobody waits any more */
        memset(rnd_buf, 0, sizeof rnd_buf);
        rnd_state = RND_IDLE;
    } else {
        rnd_result = r;
        rnd_state = RND_DONE;
    }
    taskEXIT_CRITICAL();
    LOGI("random bytes: %s%s", r == WIFI_RANDOM_OK ? "given" : r == WIFI_RANDOM_NO_ANSWER ? "none came"
         : "the module did not start", mine ? " (Wi-Fi is off: started for them, off again)" : "");
}

static void wifi_task(void *arg)
{
    /* runs shackbox-modes' code (built hard-float: VFP, NEON), the web PTT's login and keying, HamClock's feed and the other pages served; without
       this its VFP registers are not saved on a switch (tools/test_task_fp.py) */
    portTASK_USES_FLOATING_POINT();
    /* WIFI.TXT first (the remote task reads it once the card is open);
     * off if there is no card after 15 s */
    for (uint32_t t0 = now_ms(); !cfg.loaded && now_ms() - t0 < 15000;)
        vTaskDelay(pdMS_TO_TICKS(50));
    cfg.loaded = 1;
    if (!cfg.on)
        nwp_note_drop();                /* left joined by the program before, and not wanted */
    for (;;) {
        int want = cfg.on && !off_asked && !napping, busy, tci, tci_pass;

        if (want && !running && (st.state != WIFI_FAILED || (failed_at && now_ms() - failed_at > fails * START_AGAIN_MS)))
            start(0);
        if ((!want || restart_needed) && (running || st.state != WIFI_OFF)) {
            stop(off_asked >= 2);
            restart_needed = 0;
        }
        if (rnd_state == RND_ASKED)
            random_serve();
        if (!running) {
            connect_asked = scan_asked = 0;
            st.scanning = 0;                /* none will come */
            if (!wifi_roots_wanted())
                wifi_roots_set_enabled(0);  /* the row OFF and ON with the Wi-Fi off counts too */
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }
        wifi_roots_poll(wifi_roots_wanted());    /* before any connection: one opened below finds them there */
        if (connect_asked) {
            connect_asked = 0;
            join();
        }
        if (scan_asked) {
            scan_asked = 0;
            scan();
        }
        if (lost_at && now_ms() - lost_at > RETRY_MS)
            roam();
        else if (nets.n > 1 && st.state == WIFI_CONNECTING && now_ms() - join_at > JOIN_MS)
            roam();                     /* no word at all from the module: not there */
        if ((st.state == WIFI_CONNECTED || st.state == WIFI_NO_IP) &&
            now_ms() - rssi_at > RSSI_MS) {
            rssi_at = now_ms();
            read_rssi();
        }
        if ((st.state == WIFI_CONNECTING || st.state == WIFI_NO_IP) &&
            now_ms() - check_at > 5000) {
            check_at = now_ms();
            check_address();
        }
        taskENTER_CRITICAL();
        netcon_config(cfg.console, cfg.console_pass);
        tci = cfg.tci;
        tci_pass = cfg.console_pass[0] != 0;
        taskEXIT_CRITICAL();
        /* TCI has no login of its own: it opens only with a console password
         * set (web-audit M2). Outside the lock: switching off closes sockets. */
        tci_server_config(tci, tci_pass);
        if (running && cfg.power_save != ps_set)
            set_power_save(cfg.power_save);
        /* serving the network console: its sl_Select is the wait */
        busy = netcon_poll(st.state == WIFI_CONNECTED);
        busy |= udp_peer_poll(st.state == WIFI_CONNECTED);      /* the hotspot (udp_peer.h) */
        busy |= udp_bcast_poll(st.state == WIFI_CONNECTED);     /* MENU > FIELD > FIELD DAY (udp_bcast.h) */
        busy |= udp_psk_poll(st.state == WIFI_CONNECTED);       /* PSKReporter's spots (udp_psk.h, app/pskrep.h) */
        busy |= udp_ntp_poll(st.state == WIFI_CONNECTED);       /* SET > Time Set > NTP Function (udp_ntp.h) */
        busy |= tcp_client_poll(st.state == WIFI_CONNECTED);    /* MENU > TOOLS > HOME (tcp_client.h) */
        busy |= tcp_stream_poll(st.state == WIFI_CONNECTED);   /* the one long link: LOOK UP, the Heard Map, the update; Winlink (tcp_stream.h) */
        if (netcon_listening() != con_listening || netcon_client() != con_client) {
            con_listening = netcon_listening();     /* for the WLAN page */
            con_client = netcon_client();
            taskENTER_CRITICAL();
            changed();
            taskEXIT_CRITICAL();
        }
        nwp_poll();
        if (!busy)
            nwp_wait(10);               /* the NWP or another task wakes it */
    }
}

void wifi_init(void)
{
    static int started;

    if (!started) {
        started = 1;
        xTaskCreate(wifi_task, "wifi", 2048, 0, 1, 0);
    }
}

uint32_t wifi_address(int *on)
{
    uint32_t ip;

    taskENTER_CRITICAL();
    ip = st.state == WIFI_CONNECTED ? st.ip : 0;
    if (on)
        *on = cfg.on;
    taskEXIT_CRITICAL();
    return ip;
}

void wifi_status(struct wifi_status *s)
{
    taskENTER_CRITICAL();
    *s = st;
    s->on = cfg.on;
    s->console_on = cfg.console;
    s->console_has_pass = cfg.console_pass[0] != 0;
    memcpy(s->name, cfg.name, sizeof s->name);
    s->power_save = cfg.power_save;
    s->console_listening = netcon_listening();
    s->console_client = netcon_client();
    s->tci_on = cfg.tci;
    s->tci_listening = tci_server_listening();
    s->tci_clients = tci_server_clients();
    taskEXIT_CRITICAL();
}

/* ------------------------------------------------------------ requests */

void wifi_set_on(int on)
{
    taskENTER_CRITICAL();
    on = !!on;
    if (cfg.on != on) {
        cfg.on = on;
        file_dirty = 1;
    }
    if (on && st.state == WIFI_FAILED)
        st.state = WIFI_OFF;            /* a new try */
    changed();
    taskEXIT_CRITICAL();
}

int wifi_set_network(const char *ssid, const char *pass)
{
    int r;

    taskENTER_CRITICAL();
    r = wnets_put(&nets, ssid, pass ? pass : "");
    if (r >= 0) {
        choose(ssid, pass ? pass : "");
        connect_asked = 1;
        changed();
    }
    taskEXIT_CRITICAL();
    return r < 0 ? -1 : 0;
}

int wifi_saved(int i, char *ssid, int *have_pass)
{
    int there;

    taskENTER_CRITICAL();
    there = i >= 0 && i < nets.n;
    if (there) {
        memcpy(ssid, nets.net[i].ssid, sizeof nets.net[i].ssid);
        *have_pass = nets.net[i].pass[0] != 0;
    }
    taskEXIT_CRITICAL();
    return there;
}

int wifi_saved_pass(const char *ssid, char *pass)
{
    int i;

    taskENTER_CRITICAL();
    i = wnets_find(&nets, ssid);
    if (i >= 0)
        memcpy(pass, nets.net[i].pass, sizeof nets.net[i].pass);
    taskEXIT_CRITICAL();
    return i >= 0;
}

int wifi_save(const char *ssid, const char *pass)
{
    int r, mine;

    taskENTER_CRITICAL();
    mine = !strcmp(ssid, cfg.ssid);
    taskEXIT_CRITICAL();
    if (mine)
        return wifi_set_network(ssid, pass);
    taskENTER_CRITICAL();
    r = wnets_put(&nets, ssid, pass);
    if (r >= 0) {
        file_dirty = 1;
        changed();
    }
    taskEXIT_CRITICAL();
    return r < 0 ? -1 : 0;
}

int wifi_join_saved(const char *ssid)
{
    int i;

    taskENTER_CRITICAL();
    i = wnets_find(&nets, ssid);
    if (i >= 0) {
        choose(nets.net[i].ssid, nets.net[i].pass);
        connect_asked = 1;
        changed();
    }
    taskEXIT_CRITICAL();
    return i >= 0;
}

/* the one chosen forgotten: left, and none chosen (the operator picks the
 * next; a switch off and on finds a saved one) */
void wifi_forget(const char *ssid)
{
    char name[WIFI_SSID_MAX + 1];

    format(name, sizeof name, "%s", ssid);      /* (@ssid may be the list's or cfg's own) */
    taskENTER_CRITICAL();
    if (wnets_forget(&nets, name))
        file_dirty = 1;
    if (!strcmp(cfg.ssid, name)) {
        memset(cfg.ssid, 0, sizeof cfg.ssid);
        memset(cfg.pass, 0, sizeof cfg.pass);
        log_secret(0, 0);
        file_dirty = 1;
        connect_asked = 1;
    }
    changed();
    taskEXIT_CRITICAL();
}

void wifi_scan(void)
{
    taskENTER_CRITICAL();
    scan_asked = 1;
    st.scanning = 1;                    /* from now: a wifi_scan_wait sees it at once */
    taskEXIT_CRITICAL();
}

int wifi_scanning(void)
{
    return st.scanning;
}

int wifi_scan_possible(void)
{
    return cfg.on && !off_asked && !napping && st.state != WIFI_FAILED && st.state != WIFI_OFF;
}

void wifi_set_console(int on, const char *pass)
{
    taskENTER_CRITICAL();
    cfg.console = !!on;
    if (pass)
        format(cfg.console_pass, sizeof cfg.console_pass, "%s", pass);
    log_secret(1, cfg.console_pass);    /* never into the log (log.h) */
    file_dirty = 1;
    changed();
    taskEXIT_CRITICAL();
}

void wifi_set_tci(int on)
{
    taskENTER_CRITICAL();
    cfg.tci = !!on;
    file_dirty = 1;
    changed();
    taskEXIT_CRITICAL();
}

void wifi_set_power_save(int on)
{
    taskENTER_CRITICAL();
    cfg.power_save = !!on;
    file_dirty = 1;
    changed();
    taskEXIT_CRITICAL();
}

void wifi_nap(int on)
{
    taskENTER_CRITICAL();
    napping = !!on;                     /* cfg.on and WIFI.TXT as they are */
    changed();
    taskEXIT_CRITICAL();
}

int wifi_clients(void)
{
    return netcon_client() != 0 || tci_server_clients() > 0;
}

static void off_wait(int how, uint32_t ms)
{
    off_asked = how;
    for (uint32_t t0 = now_ms(); (running || st.state != WIFI_OFF) && now_ms() - t0 < ms;)
        vTaskDelay(pdMS_TO_TICKS(20));
}

void wifi_off_wait(uint32_t ms)
{
    off_wait(1, ms);
}

void wifi_leave_wait(uint32_t ms)
{
    off_wait(remote_to_program ? 3 : 2, ms);
}

int wifi_random(uint8_t *out, int n, uint32_t ms)
{
    int r = WIFI_RANDOM_LATE, asked;

    memset(out, 0, (unsigned)n);
    if (n < 1 || n > WIFI_RANDOM_MAX)
        return WIFI_RANDOM_NO_ANSWER;
    taskENTER_CRITICAL();
    asked = rnd_state == RND_IDLE;
    if (asked) {
        rnd_n = n;
        rnd_state = RND_ASKED;
    }
    taskEXIT_CRITICAL();
    if (!asked)
        return WIFI_RANDOM_LATE;
    nwp_wake();
    for (uint32_t t0 = now_ms(); rnd_state != RND_DONE && now_ms() - t0 < ms;)
        vTaskDelay(pdMS_TO_TICKS(10));
    taskENTER_CRITICAL();
    if (rnd_state == RND_DONE) {
        r = rnd_result;
        if (r == WIFI_RANDOM_OK)
            memcpy(out, rnd_buf, (unsigned)n);
        memset(rnd_buf, 0, sizeof rnd_buf);
        rnd_state = RND_IDLE;
    } else {                            /* not begun: forgotten; at work: its end throws them away */
        rnd_state = rnd_state == RND_ASKED ? RND_IDLE : RND_GIVEN_UP;
    }
    taskEXIT_CRITICAL();
    return r;
}

/* ------------------------------------------------------------ WIFI.TXT */

/* WIFI.TXT read and written, in a heap block wiped after: the file with
 * every value at its longest (SSID 32, the passwords 63, NAME 32, TCI) is
 * about 740 bytes (issue #35), and the saved networks */
#define TEXT_MAX ((1024 + WNETS_TEXT_MAX + 511) / 512 * 512)

static uint8_t *text_room(void)
{
    return heap_room(TEXT_MAX) ? pvPortMalloc(TEXT_MAX) : 0;
}

static void text_done(uint8_t *text)
{
    if (text)
        memset(text, 0, TEXT_MAX);
    vPortFree(text);
}

/* @line's value after "KEY=", or 0 */
static const char *value_of(const char *line, const char *key)
{
    unsigned n = strlen(key);

    if (strncmp(line, key, n) || line[n] != '=')
        return 0;
    return line + n + 1;
}

/* a host name mDNS can carry: letters, digits and '-' */
static int good_name(const char *s)
{
    int n = 0;

    for (; *s; s++, n++)
        if (!((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z') ||
              (*s >= '0' && *s <= '9') || *s == '-'))
            return 0;
    return n >= 1 && n <= WIFI_NAME_MAX;
}

void wifi_file_load(void)
{
    uint32_t cluster, size;
    int on = 0, console = 1;
    char ssid[WIFI_SSID_MAX + 1] = "", pass[WIFI_PASS_MAX + 1] = "";
    char cpass[WIFI_PASS_MAX + 1] = "", name[WIFI_NAME_MAX + 1] = WIFI_NAME;
    int power_save = 0, tci = 0;
    uint8_t *text = text_room();
    static struct wifi_nets got;        /* (big for the remote task's stack) */

    memset(&got, 0, sizeof got);
    if (text && ic705_dir && !fat_find_in(ic705_dir, WIFI_FILE, 0, &cluster, &size) &&
        size < TEXT_MAX && !fat_load(cluster, size, text, TEXT_MAX)) {
        char *p = (char *)text;

        text[size] = 0;
        while (*p) {
            char *line = p, *end;
            const char *v;

            while (*p && *p != '\n')
                p++;
            end = p;
            if (*p)
                p++;
            if (end > line && end[-1] == '\r')
                end--;
            *end = 0;
            if (wnets_line(&got, line))
                ;                       /* another network the radio knows */
            else if ((v = value_of(line, "WLAN")))
                on = !strcmp(v, "ON");
            else if ((v = value_of(line, "SSID")))
                format(ssid, sizeof ssid, "%s", v);
            else if ((v = value_of(line, "PASSWORD")))
                format(pass, sizeof pass, "%s", v);
            else if ((v = value_of(line, "CONSOLE")))
                console = strcmp(v, "OFF") != 0;
            else if ((v = value_of(line, "CONSOLE_PASSWORD")))
                format(cpass, sizeof cpass, "%s", v);
            else if ((v = value_of(line, "POWER_SAVE")))
                power_save = !strcmp(v, "ON");
            else if ((v = value_of(line, "TCI")))
                tci = !strcmp(v, "ON");
            else if ((v = value_of(line, "NAME")) && good_name(v))
                format(name, sizeof name, "%s", v);
        }
        char masked[LOG_MASKED_MAX];

        LOGI("%s: WLAN %s, SSID %s%s; console %s%s; TCI %s", WIFI_FILE, on ? "ON" : "OFF",
             log_mask_name(masked, sizeof masked, ssid), pass[0] ? ", with a password" : "",
             console ? "ON" : "OFF", cpass[0] ? ", with a password" : "", tci ? "ON" : "OFF");
    } else {
        LOGI("no %s: Wi-Fi off", WIFI_FILE);
    }
    text_done(text);
    if (wnets_put(&got, ssid, pass) < 0 && ssid[0])
        LOGW("%s: more networks than %d: the one chosen is joined, not saved with them", WIFI_FILE, WIFI_NETS_MAX);
    taskENTER_CRITICAL();
    nets = got;
    memset(&got, 0, sizeof got);
    cfg.on = on;
    memcpy(cfg.ssid, ssid, sizeof ssid);
    memcpy(cfg.pass, pass, sizeof pass);
    cfg.console = console;
    memcpy(cfg.console_pass, cpass, sizeof cpass);
    log_secret(0, cfg.pass);            /* never into the log (log.h) */
    log_secret(1, cfg.console_pass);
    log_secret(LOG_SECRET_SSID, cfg.ssid);
    memcpy(cfg.name, name, sizeof name);
    cfg.power_save = power_save;
    cfg.tci = tci;
    st.have_pass = pass[0] != 0;
    memcpy(st.ssid, ssid, sizeof ssid);
    cfg.loaded = 1;
    changed();
    taskEXIT_CRITICAL();
}

void wifi_file_poll(void)
{
    uint8_t *text;
    int n, r, more = 0;

    if (!file_dirty || !ic705_dir || !(text = text_room()))
        return;                         /* (no room now: the next turn) */
    taskENTER_CRITICAL();
    file_dirty = 0;
    n = format((char *)text, TEXT_MAX,
               "# Open705 Wi-Fi. WLAN ON or OFF; PASSWORD empty for an open network.\r\n"
               "# CONSOLE ON or OFF: the command line on TCP port %d;\r\n"
               "# CONSOLE_PASSWORD empty: none asked for.\r\n"
               "# NAME: the radio on the network is NAME.local (letters, digits, '-').\r\n"
               "# POWER_SAVE ON: less current, but slower and NAME.local not found.\r\n"
               "# TCI ON: receive-only TCI on TCP port %d; it opens only with a\r\n"
               "#   CONSOLE_PASSWORD set (the TCI protocol carries no login).\r\n"
               "# SAVED_SSID and the SAVED_PASSWORD after it: the other networks it knows.\r\n"
               "# The radio rewrites this file when they are changed on it.\r\n"
               "WLAN=%s\r\nSSID=%s\r\nPASSWORD=%s\r\nCONSOLE=%s\r\nCONSOLE_PASSWORD=%s\r\n"
               "NAME=%s\r\nPOWER_SAVE=%s\r\nTCI=%s\r\n",
               NETCON_PORT, TCI_PORT, cfg.on ? "ON" : "OFF", cfg.ssid, cfg.pass,
               cfg.console ? "ON" : "OFF", cfg.console_pass, cfg.name,
               cfg.power_save ? "ON" : "OFF", cfg.tci ? "ON" : "OFF");
    if (n < TEXT_MAX)
        more = wnets_write(&nets, cfg.ssid, (char *)text + n, TEXT_MAX - n);
    taskEXIT_CRITICAL();
    if (n >= TEXT_MAX || more < 0) {    /* format() says how long it would be: never past the buffer */
        LOGW("%s not saved: too long", WIFI_FILE);
        text_done(text);
        return;
    }
    n += more;
    if ((r = fat_done(fat_write(ic705_dir, WIFI_FILE, text, n, FILE_DATE, 0))))
        LOGW("%s not saved: %s", WIFI_FILE, error_name(r));
    text_done(text);
}

/* ------------------------------------------------------------ console */

/* what each state means for the user: connected or not, and why */
static const char *const state_names[] = {
    "off",
    "starting the module; not connected",
    "not connected: no network chosen (wifi scan; wifi join SSID PASSWORD)",
    "joining the network; not connected yet",
    "joined, waiting for an address from DHCP; not connected yet",
    "connected",
    "the module failed; not connected; tried again in a while (wifi on: now)",
};

static void say_ip(const char *before, uint32_t ip, const char *after)
{
    say("%s%lu.%lu.%lu.%lu%s", before, ip >> 24 & 255, ip >> 16 & 255, ip >> 8 & 255, ip & 255,
        after);
}

void wifi_say_status(void)
{
    struct wifi_status s;

    wifi_status(&s);
    say("Wi-Fi switch %s: %s\n", s.on ? "ON" : "OFF", state_names[s.state]);
    if (s.ssid[0])
        say("network \"%s\"%s\n", s.ssid, s.have_pass ? ", with a password" : ", open");
    if (s.ip) {
        say_ip("IP ", s.ip, "");
        say_ip(", gateway ", s.gateway, "");
        say(", RSSI %d dBm\n", s.rssi);
        say("name %s.local; power save %s\n", s.name, s.power_save ? "on" : "off");
    }
    if (!s.console_on)
        say("console: off\n");
    else if (s.console_client)
        say_ip("console: a client from ", s.console_client, " is in\n");
    else if (s.console_listening)
        say_ip("console: waiting for a client at ", s.ip, ":7050\n");
    else
        say("console: on, port %d once connected%s\n", NETCON_PORT,
            s.console_has_pass ? ", password set" : "");
    if (s.console_on && s.console_listening)
        say("web page: http://%s.local/ or http://%lu.%lu.%lu.%lu/, %d browser(s)\n", s.name,
            s.ip >> 24 & 255, s.ip >> 16 & 255, s.ip >> 8 & 255, s.ip & 255, web_browsers());
    if (!s.tci_on)
        say("TCI: off\n");
    else if (s.console_on && s.tci_listening)
        say("TCI: ws://%s.local:%d/, receive only, %d client(s)\n", s.name, TCI_PORT,
            s.tci_clients);
    else
        say("TCI: on, port %d once connected and with the console\n", TCI_PORT);
    if (s.version[0])
        say("module: %s", s.version);
    if (s.have_mac)
        say(", MAC %02x:%02x:%02x:%02x:%02x:%02x", s.mac[0], s.mac[1], s.mac[2], s.mac[3],
            s.mac[4], s.mac[5]);
    if (s.version[0] || s.have_mac)
        say("\n");
    if (s.msg[0])
        say("last: %s\n", s.msg);
    if (s.scanning)
        say("scanning...\n");
    else if (s.scan_n == 0)
        say("no networks found\n");
    else if (s.scan_n > 0)
        say("networks:\n");
    for (int i = 0; i < s.scan_n; i++)
        say("  %s, %d dBm, channel %d, %s\n", s.scan[i].ssid, s.scan[i].rssi, s.scan[i].channel,
            s.scan[i].secure ? "locked" : "open");
}

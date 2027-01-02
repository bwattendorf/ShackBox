/* app/upd_net.c, the online update's Wi-Fi transport, against a fake
 * Wi-Fi stream and a fake shackbox.app (tests/upd_fake_net.h):
 *  - the requests: GET /update/<channel>/MANIFEST.TXT and the files at
 *    their card paths, HTTP/1.0 to shackbox.app on 443 over the module's
 *    TLS (unchecked until #108: nothing secret goes, the planner checks
 *    every byte), the User-Agent "ShackBox" and nothing personal;
 *  - the answers: the body whole in odd pieces, the headers' tail carried;
 *    a file's Content-Length must be the manifest's size; none: to the
 *    close; the manifest at most its room;
 *  - redirects to the same host only (absolute or a path), 3 at most;
 *  - every failure a clean -1 with its reason, the link always closed
 *    after: Wi-Fi not joined, the link busy, DNS, refused, TLS, no answer
 *    (opening, sending, quiet), Wi-Fi lost mid-file, cut short, 404,
 *    another host, too long, chunked, headers too long, a bad card path. */
#include "rtos.h"
#include "host.h"
#include "upd_fake_net.h"
#include "../app/https_get.c"
#include "../app/upd_net.c"

static uint8_t body[70000];
static uint32_t body_len = 5000;
static struct fs_answer answer;         /* what fs_route gives every path but the redirects' */
static const char *redirect_from, *redirect_loc;
static const uint8_t *pack;             /* the server has the file packed */
static uint32_t pack_len;

static void route(const char *path, struct fs_answer *a)
{
    if (redirect_from && !strcmp(path, redirect_from)) {
        a->status = 302;
        a->location = redirect_loc;
        a->len = 0;
        return;
    }
    *a = answer;
    if (strlen(path) > 4 && !strcmp(path + strlen(path) - 4, ".DFZ")) {
        a->status = pack ? 200 : 404;
        a->body = pack;
        a->len = pack ? pack_len : 0;
        a->length_delta = a->no_length = a->chunked = a->long_headers = 0;
    }
}

static struct upd_net net;

static void fresh(int channel)
{
    fs_reset();
    fs_route = route;
    memset(&answer, 0, sizeof answer);
    answer.status = 200;
    answer.body = body;
    answer.len = body_len;
    redirect_from = redirect_loc = 0;
    pack = 0;
    upd_net_init(&net, channel, 1797600000u, fs_now, fs_nap);
}

/* the link let go after the call */
static int closed(void)
{
    return fs.state != TCPS_OPEN && fs.state != TCPS_OPENING && fs.opens == fs.closes;
}

/* read the open file whole into @out: its length, or -1 */
static long read_all(uint8_t *out, uint32_t room, int piece)
{
    uint32_t have = 0;

    for (;;) {
        int k = upd_net_read(&net, out + have, (uint32_t)piece < room - have ? (uint32_t)piece : room - have);

        if (k < 0)
            return -1;
        if (k == 0)
            return have;
        have += (uint32_t)k;
        if (have > room)
            return -2;
    }
}

static void test_manifest(void)
{
    uint8_t buf[4096];
    uint32_t len = 1;

    body_len = 777;
    fresh(1);
    CHECK_EQ(upd_net_manifest(&net, buf, sizeof buf, &len), 0);
    CHECK_EQ(len, 777);
    CHECK(!memcmp(buf, body, 777));
    CHECK_STR(fs.path, "/update/beta/MANIFEST.TXT");
    CHECK_STR(fs.host, "shackbox.app");
    CHECK_EQ(fs.port, 443);
    CHECK_EQ(fs.secure, TCP_STREAM_TLS_UNCHECKED);
    CHECK(net.unchecked);
    CHECK(fs_strstr(fs.req, "GET /update/beta/MANIFEST.TXT HTTP/1.0\r\n") == fs.req);
    CHECK(fs_strstr(fs.req, "\r\nHost: shackbox.app\r\n") != 0);
    CHECK(fs_strstr(fs.req, "\r\nUser-Agent: ShackBox\r\n") != 0);
    CHECK(fs_strstr(fs.req, "\r\nConnection: close\r\n") != 0);
    CHECK(!fs_strstr(fs.req, "Cookie") && !fs_strstr(fs.req, "Authorization"));
    CHECK(closed());
    CHECK_EQ(net.err, UPN_OK);

    /* the release channel's folder */
    fresh(0);
    CHECK_EQ(upd_net_manifest(&net, buf, sizeof buf, &len), 0);
    CHECK_STR(fs.path, "/update/release/MANIFEST.TXT");
    /* the beta builds', only when asked for */
    fresh(UPD_NET_TEST);
    CHECK_EQ(upd_net_manifest(&net, buf, sizeof buf, &len), 0);
    CHECK_STR(fs.path, "/update/test/MANIFEST.TXT");

    /* no Content-Length: to the close */
    fresh(1);
    answer.no_length = 1;
    CHECK_EQ(upd_net_manifest(&net, buf, sizeof buf, &len), 0);
    CHECK_EQ(len, 777);
    CHECK(closed());

    /* longer than the room: said by Content-Length, or found at the close */
    body_len = 5000;
    fresh(1);
    CHECK_EQ(upd_net_manifest(&net, buf, sizeof buf, &len), -1);
    CHECK_EQ(net.err, UPN_TOO_BIG);
    CHECK_EQ(len, 0);
    CHECK(closed());
    fresh(1);
    answer.no_length = 1;
    CHECK_EQ(upd_net_manifest(&net, buf, sizeof buf, &len), -1);
    CHECK_EQ(net.err, UPN_TOO_BIG);
    CHECK(closed());
    /* exactly the room: taken */
    body_len = 4096;
    fresh(1);
    answer.no_length = 1;
    CHECK_EQ(upd_net_manifest(&net, buf, sizeof buf, &len), 0);
    CHECK_EQ(len, 4096);

    /* an empty answer */
    body_len = 0;
    fresh(1);
    CHECK_EQ(upd_net_manifest(&net, buf, sizeof buf, &len), -1);
    CHECK_EQ(net.err, UPN_SHORT);
    CHECK(closed());

    /* 404: none published */
    body_len = 100;
    fresh(1);
    answer.status = 404;
    CHECK_EQ(upd_net_manifest(&net, buf, sizeof buf, &len), -1);
    CHECK_EQ(net.err, UPN_HTTP);
    CHECK_EQ(net.http, 404);
    CHECK(closed());
    CHECK(strlen(upd_net_why(&net)) > 5);
    CHECK_EQ(net.code, 0);              /* the module did nothing wrong */

    /* the link refused: the module's code kept, for the page and the log */
    fresh(1);
    fs.open_fails = TCPS_REFUSED;
    fs.code = -650;
    fs.address = 0xB9C76C99;
    CHECK_EQ(upd_net_manifest(&net, buf, sizeof buf, &len), -1);
    CHECK_EQ(net.err, UPN_REFUSED);
    CHECK_EQ(net.code, -650);
    CHECK_EQ(net.addr, 0xB9C76C99);
    fs.code = 0;
}

static void test_files(void)
{
    static uint8_t got[70000];

    for (uint32_t i = 0; i < sizeof body; i++)
        body[i] = (uint8_t)(i * 13 + (i >> 9));
    body_len = 65537;
    fresh(1);
    CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", body_len), 0);
    CHECK_STR(fs.path, "/update/beta/IC-705/APP.BIN");
    CHECK_EQ(read_all(got, sizeof got, 4096), (long)body_len);
    CHECK(!memcmp(got, body, body_len));
    CHECK_EQ(net.got, body_len);
    CHECK_EQ(upd_net_read(&net, got, 100), 0);  /* the end, again */
    upd_net_close(&net);
    CHECK(closed());

    /* a second file at once: the first link's rings come back a turn later */
    CHECK_EQ(upd_net_open(&net, 1, "IC-705/APPS/XARA.BIN", body_len), 0);
    CHECK_STR(fs.path, "/update/beta/IC-705/APPS/XARA.BIN");
    CHECK_EQ(read_all(got, sizeof got, 1000), (long)body_len);
    CHECK_EQ(net.got_all, 2 * body_len);
    upd_net_close(&net);
    CHECK(closed());
    CHECK_EQ(fs.opens - fs.no_pack, 2);
    CHECK_EQ(fs.no_pack, 1);            /* a packed one asked for once, not there */

    /* no Content-Length: to the close, never past the manifest's size */
    fresh(1);
    answer.no_length = 1;
    CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", body_len), 0);
    CHECK_EQ(read_all(got, sizeof got, 4096), (long)body_len);
    upd_net_close(&net);
    CHECK(closed());

    /* Content-Length not the manifest's size: refused before a byte */
    for (int d = -1; d <= 1; d += 2) {
        fresh(1);
        answer.length_delta = d;
        CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", body_len), -1);
        CHECK_EQ(net.err, UPN_SIZE);
        CHECK(closed());
    }

    /* cut short: the server closes early */
    fresh(1);
    fs.close_at = 2000;
    CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", body_len), 0);
    CHECK_EQ(read_all(got, sizeof got, 4096), -1);
    CHECK_EQ(net.err, UPN_SHORT);
    CHECK(closed());

    /* Wi-Fi lost mid-file, the link broken mid-file */
    {
        static const int lost[2] = { TCPS_NO_NET, TCPS_BROKEN };

        for (int i = 0; i < 2; i++) {
            fresh(1);
            fs.lose_at = 10000;     /* at every try */
            fs.lose_state = lost[i];
            CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", body_len), 0);
            CHECK_EQ(read_all(got, sizeof got, 4096), -1);
            CHECK_EQ(net.err, i ? UPN_LOST : UPN_NO_WIFI);
            CHECK(net.got > 0 && net.got < body_len);
            CHECK(closed());
        }
    }

    /* the server stops sending: a time-out, not a hang */
    fresh(1);
    fs.stall_at = 10000;
    CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", body_len), 0);
    {
        uint32_t t0 = fs_ms;

        CHECK_EQ(read_all(got, sizeof got, 4096), -1);
        CHECK_EQ(net.err, UPN_TIMEOUT);
        CHECK(fs_ms - t0 >= UPD_NET_TRIES * UPD_NET_QUIET_MS && fs_ms - t0 < UPD_NET_TRIES * (UPD_NET_QUIET_MS + UPD_NET_AGAIN_MS) + 1000);
    }
    CHECK(closed());

    /* a chunked answer, headers past the client's room: not taken */
    fresh(1);
    answer.chunked = 1;
    CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", body_len), -1);
    CHECK_EQ(net.err, UPN_BAD_ANSWER);
    CHECK(closed());
    fresh(1);
    answer.long_headers = 1;
    CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", body_len), -1);
    CHECK_EQ(net.err, UPN_BAD_ANSWER);
    CHECK(closed());

    /* only the planner's card paths go in a URL: nothing opened else */
    {
        static const char *const bad[] = { "", "/IC-705/APP.BIN", "ic-705/app.bin", "IC-705/A B.BIN",
                                           "IC-705/APP.BIN?x=1", "IC-705/%2e%2e/X.BIN",
                                           "IC-705/APPS/AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA.BIN" };

        for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
            fresh(1);
            CHECK_EQ(upd_net_open(&net, 0, bad[i], 100), -1);
            CHECK_EQ(fs.opens, 0);
        }
    }
}

static void test_redirects(void)
{
    static uint8_t got[8000];

    body_len = 3000;
    /* to the same host, by a path and by an absolute URL */
    fresh(1);
    redirect_from = "/update/beta/IC-705/APP.BIN";
    redirect_loc = "/update/beta/v2/IC-705/APP.BIN";
    CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", body_len), 0);
    CHECK_STR(fs.path, "/update/beta/v2/IC-705/APP.BIN");
    CHECK_EQ(read_all(got, sizeof got, 512), (long)body_len);
    upd_net_close(&net);
    CHECK(closed());
    CHECK_EQ(fs.requests, 2);
    fresh(1);
    redirect_from = "/update/beta/MANIFEST.TXT";
    redirect_loc = "https://shackbox.app/update/beta/MANIFEST.TXT?v=2";
    {
        uint32_t len;

        CHECK_EQ(upd_net_manifest(&net, got, 4096, &len), 0);
        CHECK_STR(fs.path, "/update/beta/MANIFEST.TXT?v=2");
        CHECK(closed());
    }
    /* anywhere else: refused, nothing fetched from there */
    {
        static const char *const away[] = { "https://evil.example.org/update/beta/IC-705/APP.BIN",
                                            "https://shackbox.app.example.org/x", "//evil.example.org/x",
                                            "http://shackbox.app/update/beta/IC-705/APP.BIN",
                                            "update/beta/x", "https://shackbox.app", "/a b" };

        for (unsigned i = 0; i < sizeof away / sizeof away[0]; i++) {
            fresh(1);
            redirect_from = "/update/beta/IC-705/APP.BIN";
            redirect_loc = away[i];
            CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", body_len), -1);
            CHECK_EQ(net.err, UPN_REDIRECT);
            CHECK_EQ(fs.requests, 1);
            CHECK(closed());
        }
    }
    /* a loop: 3 followed, then refused */
    fresh(1);
    redirect_from = "/update/beta/IC-705/APP.BIN";
    redirect_loc = "/update/beta/IC-705/APP.BIN";
    CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", body_len), -1);
    CHECK_EQ(net.err, UPN_REDIRECT);
    CHECK_EQ(fs.requests, UPD_NET_REDIRECTS + 1);
    CHECK(closed());
}

/* one file's connection failing (seen on the radio, 2026-12-27: the 17th
 * file's TLS handshake timed out, and the whole download ended) */
static void test_again(void)
{
    static uint8_t got[70000];
    static const struct { int state, err, again; } f[] = {
        { TCPS_REFUSED, UPN_REFUSED, 1 }, { TCPS_TIMEOUT, UPN_TIMEOUT, 1 }, { TCPS_BROKEN, UPN_LOST, 1 },
        { TCPS_NO_HOST, UPN_NO_HOST, 1 }, { TCPS_NO_NET, UPN_NO_WIFI, 0 }, { TCPS_NOT_VERIFIED, UPN_TLS, 0 },
    };

    body_len = 5000;
    for (unsigned i = 0; i < sizeof f / sizeof f[0]; i++) {
        uint32_t t0;

        /* it passes: the file whole, after the pauses */
        fresh(1);
        fs.open_fails = f[i].state;
        fs.fail_opens = UPD_NET_TRIES - 1;
        t0 = fs_ms;
        CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", body_len), f[i].again ? 0 : -1);
        if (f[i].again) {
            CHECK(fs_ms - t0 >= (UPD_NET_TRIES - 1) * UPD_NET_AGAIN_MS);
            CHECK_EQ(read_all(got, sizeof got, 4096), body_len);
            CHECK(!memcmp(got, body, body_len));
            CHECK_EQ(net.got_all, body_len);
        }
        CHECK(closed());
        /* it stays: given up, its reason kept */
        fresh(1);
        fs.open_fails = f[i].state;
        CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", body_len), -1);
        CHECK_EQ(net.err, f[i].err);
        CHECK_EQ(fs.opens, f[i].again ? UPD_NET_TRIES : 1);
        CHECK(closed());
    }
    /* cut mid-file (the radio's second download: file 25 of 45): the rest
     * is asked for, and every byte is there once */
    body_len = 50000;
    for (int how = 0; how < 3; how++) {
        fresh(1);
        *(how == 0 ? &fs.close_at : how == 1 ? &fs.lose_at : &fs.stall_at) = 20000;
        fs.lose_state = TCPS_BROKEN;
        CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", body_len), 0);
        CHECK_EQ(read_all(got, sizeof got, 1500), (long)body_len);
        CHECK(!memcmp(got, body, body_len));
        CHECK_EQ(net.got_all, body_len);
        CHECK_EQ(fs.opens - fs.no_pack, 3);
        CHECK_EQ(fs.ranges, 2);
        CHECK_STR(fs.path, "/update/beta/IC-705/APP.BIN");
        CHECK(closed());
        /* a server that starts again from byte 0 is not taken */
        fresh(1);
        *(how == 0 ? &fs.close_at : how == 1 ? &fs.lose_at : &fs.stall_at) = 20000;
        fs.lose_state = TCPS_BROKEN;
        fs.no_range = 1;
        CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", body_len), 0);
        CHECK_EQ(read_all(got, sizeof got, 1500), -1);
        CHECK_EQ(net.err, UPN_BAD_ANSWER);
        CHECK(closed());
        /* nor another part of the file, or a part of another file, even of the right length */
        for (int w = 1; w <= 2; w++) {
            fresh(1);
            *(how == 0 ? &fs.close_at : how == 1 ? &fs.lose_at : &fs.stall_at) = 20000;
            fs.lose_state = TCPS_BROKEN;
            fs.wrong_range = w;
            CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", body_len), 0);
            CHECK_EQ(read_all(got, sizeof got, 1500), -1);
            CHECK_EQ(net.err, UPN_BAD_ANSWER);
            CHECK(closed());
        }
    }
    /* the last bytes and the close between a read and the look at the state:
     * no cut at all, nothing asked again */
    fresh(1);
    fs.late = 1;
    CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", body_len), 0);
    CHECK_EQ(read_all(got, sizeof got, 1500), (long)body_len);
    CHECK(!memcmp(got, body, body_len));
    CHECK_EQ(fs.late, 3);
    CHECK_EQ(fs.opens - fs.no_pack, 1);
    /* an answer that is no is not asked again */
    fresh(1);
    answer.status = 404;
    CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", body_len), -1);
    CHECK_EQ(fs.opens - fs.no_pack, 1);
}

/* CHECK too: each try goes to another of shackbox.app's addresses
 * (wifi/tcp_stream.c), so one blocked address is not "no manifest" (#248) */
static void test_manifest_again(void)
{
    static const struct { int state, err, again; } f[] = {
        { TCPS_REFUSED, UPN_REFUSED, 1 }, { TCPS_BROKEN, UPN_LOST, 1 }, { TCPS_NO_HOST, UPN_NO_HOST, 1 },
        { TCPS_TIMEOUT, UPN_TIMEOUT, 1 }, { TCPS_NO_NET, UPN_NO_WIFI, 0 }, { TCPS_NOT_VERIFIED, UPN_TLS, 0 },
    };
    uint8_t buf[4096];
    uint32_t len, t0;

    body_len = 777;
    for (unsigned i = 0; i < sizeof f / sizeof f[0]; i++) {
        fresh(1);
        fs.open_fails = f[i].state;
        fs.fail_opens = UPD_NET_TRIES - 1;
        CHECK_EQ(upd_net_manifest(&net, buf, sizeof buf, &len), f[i].again ? 0 : -1);
        CHECK_EQ(len, f[i].again ? 777 : 0);
        CHECK_EQ(net.err, f[i].again ? UPN_OK : f[i].err);
        CHECK_EQ(net.got_all, 0);
        CHECK(closed());
        fresh(1);                       /* it stays: given up, its reason kept */
        fs.open_fails = f[i].state;
        CHECK_EQ(upd_net_manifest(&net, buf, sizeof buf, &len), -1);
        CHECK_EQ(net.err, f[i].err);
        CHECK_EQ(fs.opens, f[i].again ? UPD_NET_TRIES : 1);
        CHECK(closed());
    }
    /* cut in the middle at every try: whole or not at all */
    fresh(1);
    fs.lose_at = 300;
    fs.lose_state = TCPS_BROKEN;
    CHECK_EQ(upd_net_manifest(&net, buf, sizeof buf, &len), -1);
    CHECK_EQ(len, 0);
    CHECK_EQ(fs.opens, UPD_NET_TRIES);
    /* an answer that is no is not asked again */
    fresh(1);
    answer.status = 404;
    CHECK_EQ(upd_net_manifest(&net, buf, sizeof buf, &len), -1);
    CHECK_EQ(fs.opens, 1);
    /* silence costs two time-outs at most, not four */
    fresh(1);
    fs.never_opens = 1;
    t0 = fs_ms;
    CHECK_EQ(upd_net_manifest(&net, buf, sizeof buf, &len), -1);
    CHECK_EQ(net.err, UPN_TIMEOUT);
    CHECK_EQ(fs.opens, 2);
    CHECK(fs_ms - t0 < 2 * UPD_NET_OPEN_MS + UPD_NET_AGAIN_MS + 1000);
    CHECK(closed());
}

static void test_link(void)
{
    uint8_t buf[4096];
    uint32_t len, t0;
    static const struct { int state, err; } opens[] = {
        { TCPS_NO_NET, UPN_NO_WIFI }, { TCPS_NO_HOST, UPN_NO_HOST }, { TCPS_REFUSED, UPN_REFUSED },
        { TCPS_NO_SOCKET, UPN_REFUSED }, { TCPS_NOT_VERIFIED, UPN_TLS }, { TCPS_TIMEOUT, UPN_TIMEOUT },
        { TCPS_BROKEN, UPN_LOST },
    };

    body_len = 500;
    for (unsigned i = 0; i < sizeof opens / sizeof opens[0]; i++) {
        fresh(1);
        fs.open_fails = opens[i].state;
        CHECK_EQ(upd_net_manifest(&net, buf, sizeof buf, &len), -1);
        CHECK_EQ(net.err, opens[i].err);
        CHECK(closed());
        CHECK_EQ(fs.requests, 0);       /* nothing sent */
    }
    /* the one link held by another page: tried a while, then "busy" */
    fresh(1);
    fs.refuse_open = 1;
    fs.refuse_state = TCPS_IDLE;
    t0 = fs_ms;
    CHECK_EQ(upd_net_manifest(&net, buf, sizeof buf, &len), -1);
    CHECK_EQ(net.err, UPN_BUSY);
    CHECK(fs_ms - t0 >= UPD_NET_REOPEN_MS && fs_ms - t0 < UPD_NET_REOPEN_MS + 1000);
    CHECK_EQ(fs.opens, 0);
    /* no heap for the rings: at once */
    fresh(1);
    fs.refuse_open = 1;
    fs.refuse_state = TCPS_NO_MEM;
    CHECK_EQ(upd_net_manifest(&net, buf, sizeof buf, &len), -1);
    CHECK_EQ(net.err, UPN_NO_MEM);
    /* lost while the headers come */
    fresh(1);
    fs.lose_at = 10;
    fs.lose_state = TCPS_BROKEN;
    CHECK_EQ(upd_net_manifest(&net, buf, sizeof buf, &len), -1);
    CHECK_EQ(net.err, UPN_LOST);
    CHECK(closed());
    /* every reason has words */
    for (int e = 1; e < UPN_N; e++) {
        net.err = e;
        CHECK(strlen(upd_net_why(&net)) > 5);
    }
}

/* the file packed on the server: half the bytes over the link, the same out;
 * cut, gone, damaged or no memory */
static void test_packed(void)
{
    static uint8_t z[90000], out[70010];
    size_t heap0;
    FILE *fp;

    for (uint32_t i = 0; i < 60000; i++)
        body[i] = (uint8_t)(i % 97 * (i / 1000));
    if (!(fp = fopen("pk.d", "wb")))
        return;
    fwrite(body, 1, 60000, fp);
    fclose(fp);
    CHECK_EQ(system("python3 -c \"import zlib;open('pk.z','wb').write(zlib.compress(open('pk.d','rb').read(),9))\""), 0);
    fp = fopen("pk.z", "rb");
    CHECK(fp != 0);
    pack_len = (uint32_t)fread(z, 1, sizeof z, fp);
    fclose(fp);
    CHECK(pack_len > 700 && pack_len < 30000);
    body_len = 60000;
    heap0 = host_heap_used;

    fresh(1);
    pack = z;
    CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", 60000), 0);
    CHECK(!strcmp(fs.path, "/update/beta/IC-705/APP.BIN.DFZ"));
    CHECK_EQ(read_all(out, sizeof out, 1000), 60000);
    CHECK(!memcmp(out, body, 60000));
    CHECK_EQ(fs.requests, 1);
    upd_net_close(&net);
    CHECK(closed());
    CHECK_EQ(host_heap_used, heap0);
    /* cut at many places: the rest of the packed bytes, the same out */
    for (int at = 200; at < (int)pack_len; at += 311) {
        fresh(1);
        pack = z;
        CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", 60000), 0);
        fs.close_at = at;
        for (uint32_t have = 0;;) {
            int k = upd_net_read(&net, out + have, 777);

            if (fs.requests > 1)
                fs.close_at = -1;
            CHECK(k >= 0);
            if (k <= 0) {
                CHECK_EQ(have, 60000);
                break;
            }
            have += (uint32_t)k;
        }
        CHECK(!memcmp(out, body, 60000));
        upd_net_close(&net);
        CHECK(closed());
        CHECK_EQ(host_heap_used, heap0);
    }
    /* none there: the plain file, and no more packed ones asked for */
    fresh(1);
    CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", 60000), 0);
    CHECK_EQ(read_all(out, sizeof out, 1000), 60000);
    CHECK(!memcmp(out, body, 60000));
    upd_net_close(&net);
    CHECK_EQ(upd_net_open(&net, 1, "IC-705/DSPPROG.BIN", 60000), 0);
    CHECK_EQ(fs.no_pack, 1);
    CHECK_EQ(fs.requests, 2);
    upd_net_close(&net);
    CHECK(closed());
    CHECK_EQ(host_heap_used, heap0);
    /* larger than the file it is of: not taken, the plain one */
    fresh(1);
    pack = z;
    body_len = 500;
    answer.len = 500;
    CHECK_EQ(upd_net_open(&net, 0, "IC-705/APP.BIN", 500), 0);
    CHECK_EQ(read_all(out, sizeof out, 1000), 500);
    upd_net_close(&net);
    CHECK_EQ(host_heap_used, heap0);
    body_len = 60000;
    /* damaged: a clean failure, or bytes the planner's SHA-256 refuses */
    for (uint32_t at = 0; at < pack_len; at += 97) {
        long r;

        z[at] ^= 0x41;
        fresh(1);
        pack = z;
        if (!upd_net_open(&net, 0, "IC-705/APP.BIN", 60000)) {
            r = read_all(out, sizeof out, 1000);
            CHECK(r < 0 || r != 60000 || memcmp(out, body, 60000) || at >= pack_len - 4);
        }
        upd_net_close(&net);
        CHECK(closed());
        CHECK_EQ(host_heap_used, heap0);
        z[at] ^= 0x41;
    }
    body_len = 5000;
    remove("pk.d");
    remove("pk.z");
}

int main(void)
{
    test_manifest();
    test_files();
    test_redirects();
    test_again();
    test_manifest_again();
    test_link();
    fs_reset();
    test_packed();
    return check_done("test_upd_net");
}

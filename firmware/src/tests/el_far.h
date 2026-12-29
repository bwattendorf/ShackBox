/* The other end for the EchoLink tests: a directory server and a station,
 * made up from the byte layouts (docs/ECHOLINK_RESEARCH.md), not with the
 * library under test. Nothing here opens a socket. */
#ifndef EL_FAR_H
#define EL_FAR_H

#ifndef LIB_H                           /* the radio's own lib.h has the few it needs */
#include <string.h>
#endif

/* where @w starts in @t, 0 nowhere */
static const char *far_find(const char *t, const char *w)
{
    for (; *t; t++)
        if (!strncmp(t, w, strlen(w)))
            return t;
    return 0;
}

static struct {
    /* the directory: one connection */
    int open, opens, state, busy, down, wrote, take, logins, lists, gone;
    char host[64];
    unsigned port;
    unsigned char in[256], out[4096];
    int in_n, out_n, out_at;
    char pw[32];                        /* the right one */
    int not_valid, hush, cut;
    char last[256];                     /* the last sign-in record */
    int last_n;
    /* the station */
    unsigned ip;
    int up, uopen, uready, refuse, silent, byes, whos, sounds, texts;
    unsigned char from[8][200];
    int from_n[8], from_control[8], waiting;
} far;

static const char far_list[] =
    "@@@\n5\n \nMade-up directory\n    \n127.0.0.1\n"
    "*ECHOTEST*\nConference Server [BUSY 07:01]\n9999\n10.0.0.1\n"
    "Q1DEMO-R\nSample City 146.52 [ON 06:59]\n123456\n10.0.0.2\n"
    "Q1DEMO-L\nSample City link [ON 06:59]\n123457\n10.0.0.3\n"
    "Q0TST\nAnytown [ON 07:02]\n654321\n10.0.0.4\n+++";

static int far_open(const char *host, unsigned port)
{
    if (far.open || far.busy)
        return -1;
    far.open = 1;
    far.opens++;
    memset(far.host, 0, sizeof far.host);
    for (int i = 0; host[i] && i < 63; i++)
        far.host[i] = host[i];
    far.port = port;
    far.in_n = far.out_n = far.out_at = 0;
    far.state = far.down ? -1 : 0;
    return 0;
}

static int far_state(void)
{
    if (!far.state && !far.hush)
        far.state = 1;
    return far.state;
}

static void far_say(const char *t, int n)
{
    memcpy(far.out, t, (size_t)n);
    far.out_n = n;
}

static int far_write(const unsigned char *p, int n)
{
    memcpy(far.in + far.in_n, p, (size_t)n);
    far.in_n += n;
    if (far.in[0] == 'l') {
        far.logins++;
        memcpy(far.last, far.in, (size_t)far.in_n);
        far.last_n = far.in_n;
        far.last[far.in_n] = 0;
        if (far_find(far.last, "\rOFF-V")) {
            far.gone++;
        }
        far_say("OK2.6", 5);
    } else if (far.in[0] == 's') {
        const char *pw = far_find(far.last, "\xAC\xAC");
        int k = (int)strlen(far.pw);

        far.lists++;
        if (far.not_valid)
            far_say("@@@\n1\n \nNOT LOGGED IN   \n    \n127.0.0.1\n+++", 43);
        else if (!pw || strncmp(pw + 2, far.pw, (size_t)k) || pw[2 + k] != '\r')
            far_say("@@@\n1\n \nINCORRECT PASSWORD\n    \n127.0.0.1\n+++", 46);
        else
            far_say(far_list, far.cut ? 90 : (int)sizeof far_list - 1);
    }
    return n;
}

static int far_read(unsigned char *p, int cap)
{
    int n = far.out_n - far.out_at;

    if (n > (far.take ? far.take : 37))
        n = far.take ? far.take : 37;   /* in small pieces */
    if (n > cap)
        n = cap;
    memcpy(p, far.out + far.out_at, (size_t)n);
    far.out_at += n;
    if (far.out_n && far.out_at == far.out_n)
        far.state = 2;                  /* and it closes */
    return n;
}

static void far_close(void)
{
    far.open = 0;
}

/* ---- the station */

static void far_to_us(int control, const unsigned char *p, int n)
{
    if (far.waiting < 8) {
        memcpy(far.from[far.waiting], p, (size_t)n);
        far.from_control[far.waiting] = control;
        far.from_n[far.waiting++] = n;
    }
}

static void far_who(void)
{
    static const unsigned char who[] = "\xC0\xC9\0\1\0\0\0\0" "\xC1\xCA\0\7\0\0\0\0" "\2\x13" "Q1DEMO-R       Demo\0\0\0";

    far_to_us(1, who, 40);
}

static void far_bye(void)
{
    static const unsigned char bye[] = "\xC0\xC9\0\1\0\0\0\0" "\xC1\xCB\0\3\0\0\0\0" "\7jan2002";

    far_to_us(1, bye, 24);
}

static void far_sound(void)
{
    unsigned char s[144] = { 0xC0, 3 };

    for (int i = 0; i < 4; i++)
        s[12 + 33 * i] = 0xD0;
    far_to_us(0, s, 144);
}

static void far_station(int control, const unsigned char *p, int n)
{
    if (!control) {
        if (n == 144 && p[0] == 0xC0 && p[1] == 3)
            far.sounds++;
        else if (n > 6 && !memcmp(p, "oNDATA", 6))
            far.texts++;
        return;
    }
    if (n < 20 || p[0] != 0xC0 || p[1] != 0xC9)
        return;
    if (p[9] == 0xCB) {
        far.byes++;
        far.up = 0;
    } else if (p[9] == 0xCA) {
        far.whos++;
        if (far.silent)
            return;
        if (far.refuse) {
            far_bye();
            return;
        }
        far.up = 1;
        far_who();
    }
}

#endif

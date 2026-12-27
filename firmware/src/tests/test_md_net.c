/* md (remote/debug.c) over the network: refused, nothing read. It reads
 * any address, so from the Wi-Fi console it could print the Wi-Fi and
 * console passwords out of RAM, or stop the bus on a missing register
 * (cloud/web-audit H1). Only the USB console may use it, as go; and not
 * even that while an app has a password or an opened key in RAM
 * (remote_secret(): LOG SEND), nor any further once it has. */
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "host.h"
#include "../remote/debug.c"

static int local = 1, leave_ok = 1;
static char out[512];
extern int host_secret;                 /* tests/host/private.c */
#define secret host_secret
static int lines, secret_at;    /* it comes after so many of md's lines; 0 not */

int remote_local(void) { return local; }
int remote_may_leave(const char *what) { (void)what; return leave_ok; }
int tx_guard_raw_ok(int l) { (void)l; return 0; }
const char *tx_guard_raw_why(int l) { (void)l; return "off"; }
void usb_flush(uint32_t ms) { (void)ms; }
void usb_stop(void) {}
void remote_poll(void) {}
int remote_send(const void *p, int n) { (void)p; return n; }
void cache_code_written(void) {}
void say(const char *fmt, ...)
{
    va_list ap;
    size_t n = strlen(out);

    va_start(ap, fmt);
    vsnprintf(out + n, sizeof out - n, fmt, ap);
    va_end(ap);
    if (strchr(fmt, ':') && secret_at && ++lines == secret_at)
        secret = 1;
}
uint32_t parse_number(const char *s, int base, int *ok)
{
    char *end;
    unsigned long v = strtoul(s, &end, base);

    *ok = *s && !*end;
    return (uint32_t)v;
}

static void net_refused(void)
{
    /* an address that would fault on the PC: reading it would stop the test */
    char *a0[] = { "0" }, *a1[] = { "10", "4", "8" }, *a2[] = { "zz" };

    local = 0;
    out[0] = 0;
    CHECK_EQ(cmd_md(1, a0), CMD_OK);
    CHECK_STR(out, "md: refused; the USB console only\n");
    out[0] = 0;
    CHECK_EQ(cmd_md(3, a1), CMD_OK);
    CHECK_STR(out, "md: refused; the USB console only\n");
    out[0] = 0;                         /* a bad address is still a usage error first */
    CHECK_EQ(cmd_md(1, a2), CMD_USAGE);
    CHECK_STR(out, "");
}

static void usb_reads(void)
{
    static uint32_t word = 0x12345678;
    char addr[24], *a[] = { addr, "1" };

    if (sizeof(void *) != 4)            /* md takes 32-bit addresses: a 64-bit PC can't point at word */
        return;
    local = 1;
    snprintf(addr, sizeof addr, "%lx", (unsigned long)(uintptr_t)&word);
    out[0] = 0;
    CHECK_EQ(cmd_md(2, a), CMD_OK);
    CHECK(strstr(out, "12345678") != NULL);
}

/* the USB console, while a password is typed or a key is open: nothing is
 * read; one that comes in the middle of it ends it */
static void secret_refused(void)
{
    char *none[] = { "0" }, *a[] = { "20000000", "64", "8" };

    local = 1;
    secret = 1;
    out[0] = 0;
    CHECK_EQ(cmd_md(1, none), CMD_OK);
    CHECK_STR(out, "md: refused while a password or a key is in memory\n");
    for (uint32_t i = 0; i < 64; i++)   /* the host's memory: a cell an address */
        REG8(0x20000000u + i) = i < 32 ? 0x41 : 0x42;
    secret = 0;
    out[0] = 0;
    CHECK_EQ(cmd_md(3, a), CMD_OK);     /* else as always */
    CHECK(strstr(out, "20000030: 42 42") != NULL);
    secret_at = 2;                      /* it comes as the second line begins */
    out[0] = 0;
    CHECK_EQ(cmd_md(3, a), CMD_OK);
    CHECK(strstr(out, "20000010: 41 41") != NULL);
    CHECK(!strstr(out, "42") && strstr(out, "md: stopped") != NULL);
    secret = secret_at = 0;
}

int main(void)
{
    net_refused();
    secret_refused();
    usb_reads();
    return check_done("test_md_net");
}

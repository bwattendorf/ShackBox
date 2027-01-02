/* A DNS question and its answer (lib/dns_msg.c): the question's bytes, an
 * A answer whole, cut short at every byte, spoilt at every byte and made up
 * at random, name pointers that loop, another question's answer, other
 * records, and addresses that are not on the Internet. Each packet lies in a
 * block of exactly its size, so that one byte read too far is caught. */
#include "host.h"
#include "lib.h"
#include "dns_msg.h"

void *malloc(__SIZE_TYPE__ n);
void free(void *p);

#define NAME "shackbox.app"
#define ID 0x1234
#define GOOD 0xB9C76C99u

static uint8_t pk[1200];
static int pn;

static void rr(int type, int cls, const uint8_t *d, int len)
{
    static const uint8_t own[2] = { 0xC0, 12 };         /* the question's name */

    memcpy(pk + pn, own, 2);
    pk[pn + 2] = (uint8_t)(type >> 8);
    pk[pn + 3] = (uint8_t)type;
    pk[pn + 4] = 0;
    pk[pn + 5] = (uint8_t)cls;
    memset(pk + pn + 6, 0, 4);
    pk[pn + 10] = (uint8_t)(len >> 8);
    pk[pn + 11] = (uint8_t)len;
    memcpy(pk + pn + 12, d, (uint32_t)len);
    pn += 12 + len;
    pk[7]++;
}

static void a(uint32_t ip)
{
    uint8_t d[4] = { (uint8_t)(ip >> 24), (uint8_t)(ip >> 16), (uint8_t)(ip >> 8), (uint8_t)ip };

    rr(DNS_A, DNS_IN, d, 4);
}

static void begin(void)
{
    pn = dns_ask(NAME, DNS_A, ID, pk, sizeof pk);
    pk[2] |= 0x80;
    pk[3] = 0x80;
}

static int reads(const uint8_t *p, int n, uint32_t *ip)
{
    uint8_t *t = malloc((__SIZE_TYPE__)(n ? n : 1));
    int r;

    memcpy(t, p, (uint32_t)n);
    r = dns_a_read(t, n, NAME, ID, ip);
    free(t);
    CHECK(r == DNS_OK ? dns_public(*ip) : !*ip);
    return r;
}

static void test_ask(void)
{
    static const uint8_t want[] = { 0x12, 0x34, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 8, 's', 'h', 'a', 'c', 'k', 'b', 'o', 'x',
                                    3, 'a', 'p', 'p', 0, 0, 1, 0, 1 };
    uint8_t o[DNS_ASK_MAX];
    char name[DNS_NAME_MAX + 2];

    CHECK_EQ(dns_ask(NAME, DNS_A, ID, o, sizeof o), (int)sizeof want);
    CHECK(!memcmp(o, want, sizeof want));
    CHECK_EQ(dns_ask(NAME, DNS_A, ID, o, (int)sizeof want), (int)sizeof want);
    CHECK_EQ(dns_ask(NAME, DNS_A, ID, o, (int)sizeof want - 1), -1);
    CHECK_EQ(dns_ask("", DNS_A, ID, o, sizeof o), -1);
    CHECK_EQ(dns_ask("a..b", DNS_A, ID, o, sizeof o), -1);
    memset(name, 'x', sizeof name);
    name[64] = 0;                       /* a part over 63 */
    CHECK_EQ(dns_ask(name, DNS_A, ID, o, sizeof o), -1);
    name[40] = '.';
    name[64] = 'x';
    name[DNS_NAME_MAX - 1] = 0;         /* the longest name there is room for */
    CHECK_EQ(dns_ask(name, DNS_A, ID, o, sizeof o), 12 + DNS_NAME_MAX - 1 + 2 + 4);
    name[DNS_NAME_MAX - 1] = 'x';
    name[DNS_NAME_MAX] = 0;
    CHECK_EQ(dns_ask(name, DNS_A, ID, o, sizeof o), -1);
}

static void test_a(void)
{
    static const uint8_t v6[16] = { 0x26, 6 }, cname[] = { 1, 'x', 0xC0, 12 };
    uint32_t ip;
    int n;

    begin();
    a(GOOD);
    a(GOOD + 0x100);
    CHECK_EQ(reads(pk, pn, &ip), DNS_OK);
    CHECK_EQ(ip, GOOD);                 /* the first */
    for (int k = 0; k < pn; k++)        /* cut short anywhere: nothing of it */
        CHECK_EQ(reads(pk, k, &ip), DNS_BAD);

    pk[0] ^= 1;
    CHECK_EQ(reads(pk, pn, &ip), DNS_BAD);      /* another question's number */
    pk[0] ^= 1;
    pk[2] &= 0x7F;
    CHECK_EQ(reads(pk, pn, &ip), DNS_BAD);      /* a question */
    pk[2] |= 0x82;
    CHECK_EQ(reads(pk, pn, &ip), DNS_BAD);      /* said to be cut short */
    pk[2] &= (uint8_t)~2;
    pk[13] = 'z';
    CHECK_EQ(reads(pk, pn, &ip), DNS_BAD);      /* another name */
    pk[13] = 'S';
    CHECK_EQ(reads(pk, pn, &ip), DNS_OK);       /* capitals are the same name */
    pk[13] = 's';
    pk[27] = 28;
    CHECK_EQ(reads(pk, pn, &ip), DNS_BAD);      /* another type asked */
    pk[27] = 1;
    pk[29] = 3;
    CHECK_EQ(reads(pk, pn, &ip), DNS_BAD);      /* another class */
    pk[29] = 1;
    pk[5] = 2;
    CHECK_EQ(reads(pk, pn, &ip), DNS_BAD);      /* two questions */
    pk[5] = 1;
    for (int k = 1; k < 16; k++) {
        pk[3] = (uint8_t)(0x80 | k);
        CHECK_EQ(reads(pk, pn, &ip), DNS_NONE); /* no such name, refused ...: the next server at once */
    }
    pk[3] = 0x80;

    begin();                            /* no record; others only; then ours among them */
    CHECK_EQ(reads(pk, pn, &ip), DNS_NONE);
    rr(28, DNS_IN, v6, 16);
    rr(5, DNS_IN, cname, sizeof cname);
    rr(DNS_A, 3, v6, 4);
    rr(DNS_A, DNS_IN, v6, 16);
    rr(DNS_A, DNS_IN, v6, 3);
    CHECK_EQ(reads(pk, pn, &ip), DNS_NONE);
    a(GOOD);
    CHECK_EQ(reads(pk, pn, &ip), DNS_OK);
    CHECK_EQ(ip, GOOD);

    begin();                            /* an A record of another name */
    n = pn;
    a(GOOD);
    pk[n + 1] = 12 + 9;                 /* "app" */
    CHECK_EQ(reads(pk, pn, &ip), DNS_NONE);
    pk[n + 1] = (uint8_t)n;             /* a name that points at itself, or on: no end */
    CHECK_EQ(reads(pk, pn, &ip), DNS_BAD);
    pk[n + 1] = (uint8_t)(n + 2);
    CHECK_EQ(reads(pk, pn, &ip), DNS_BAD);
    pk[n] = 0xFF;
    pk[n + 1] = 0xFF;
    CHECK_EQ(reads(pk, pn, &ip), DNS_BAD);
    pk[n] = 0x80;                       /* neither a part nor a pointer */
    CHECK_EQ(reads(pk, pn, &ip), DNS_BAD);

    begin();                            /* more records said than there are */
    a(GOOD);
    pk[6] = 0xFF;
    CHECK_EQ(reads(pk, pn, &ip), DNS_BAD);
}

static void test_public(void)
{
    static const uint32_t no[] = { 0, 1, 0x0A000001, 0x64400001, 0x647FFFFF, 0x7F000001, 0xA9FE0101, 0xAC100001, 0xAC1FFFFF,
                                   0xC0000001, 0xC0000201, 0xC0A80101, 0xC6120001, 0xC6336401, 0xCB007101, 0xE0000001,
                                   0xF0000001, 0xFFFFFFFF };
    static const uint32_t yes[] = { GOOD, 0x01010101, 0x08080808, 0x643FFFFF, 0x64800000, 0xAC0FFFFF, 0xAC200000,
                                    0xC0A70101, 0xC0A90101, 0xDFFFFFFF };
    uint32_t ip;

    for (unsigned i = 0; i < sizeof no / sizeof no[0]; i++) {
        CHECK(!dns_public(no[i]));
        begin();
        a(no[i]);
        CHECK_EQ(reads(pk, pn, &ip), DNS_NONE);
        a(GOOD);                        /* ... and a good one after it */
        CHECK_EQ(reads(pk, pn, &ip), DNS_OK);
        CHECK_EQ(ip, GOOD);
    }
    for (unsigned i = 0; i < sizeof yes / sizeof yes[0]; i++)
        CHECK(dns_public(yes[i]));
}

static uint32_t rnd(void)
{
    static uint32_t x = 2463534242u;

    x ^= x << 13;
    x ^= x >> 17;
    return x ^= x << 5;
}

static void test_fuzz(void)
{
    static uint8_t good[1200], t[1200];
    uint32_t ip;
    int n, ok = 0;

    begin();
    a(0xC0A80101);
    rr(5, DNS_IN, (const uint8_t *)"\1x\xC0\x0C", 4);
    a(GOOD);
    a(GOOD + 0x100);
    n = pn;
    memcpy(good, pk, (uint32_t)n);
    for (int i = 0; i < n; i++)         /* every byte, every value */
        for (int v = 0; v < 256; v++) {
            memcpy(t, good, (uint32_t)n);
            t[i] = (uint8_t)v;
            ok += reads(t, n, &ip) == DNS_OK;
        }
    CHECK(ok > 256);
    for (int i = 0; i < 200000; i++) {
        int k = n;

        memcpy(t, good, (uint32_t)n);
        for (int j = (int)(rnd() % 6); j >= 0; j--)     /* after the question too: half of them there */
            t[j & 1 ? rnd() % (uint32_t)n : 30 + rnd() % (uint32_t)(n - 30)] = (uint8_t)(rnd() % 4 ? rnd() : 0xC0);
        if (!(rnd() % 4))
            k = (int)(rnd() % (uint32_t)(n + 1));
        reads(t, k, &ip);
    }
    for (int i = 0; i < 50000; i++) {   /* a good question, then anything */
        int k = 30 + (int)(rnd() % 482);

        memcpy(t, good, 30);
        for (int j = 30; j < k; j++)
            t[j] = (uint8_t)rnd();
        t[6] = (uint8_t)rnd();
        reads(t, k, &ip);
    }
}

int main(void)
{
    test_ask();
    test_a();
    test_public();
    test_fuzz();
    return check_done("test_dns_msg");
}

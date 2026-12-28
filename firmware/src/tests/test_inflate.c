/* app/inflate.c against Python's zlib: texts, noise, runs and firmware-like
 * data at every level and strategy, taken in pieces of many sizes; and bad
 * input (cut, changed, noise): always an end, never a byte outside */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "../app/inflate.c"

static const char *const make =
    "import zlib,random\n"
    "r=random.Random(705)\n"
    "t=b''.join(b'%d the quick brown fox %d\\n'%(i,i*i) for i in range(9000))\n"
    "n=bytes(r.randrange(256) for _ in range(90000))\n"
    "m=b''.join(bytes([r.randrange(20)])*r.randrange(1,400) for _ in range(900))\n"
    "f=b''.join((r.randrange(1<<20)*4+0x20200000).to_bytes(4,'little') if r.random()<.5 else b'\\xe5\\x9d\\x10\\x00' for _ in range(40000))\n"
    "far=n[:32768]+n[:300]+n[:32000]+n[:32768]\n"
    "k=0\n"
    "for d in (b'',b'a',b'ab'*3,t,n,m,f,far,bytes(200000)):\n"
    " for l in (0,1,6,9):\n"
    "  for s in (0,2,3,4):\n"
    "   c=zlib.compressobj(l,8,15,8,s); z=c.compress(d[:len(d)//2])+(c.flush(zlib.Z_FULL_FLUSH) if l==1 else b'')+c.compress(d[len(d)//2:])+c.flush()\n"
    "   open('inf%d.z'%k,'wb').write(z); open('inf%d.d'%k,'wb').write(d); k+=1\n";

static uint8_t z[400000], d[400000], out[400100];
static uint32_t zn, dn, at, pulled;

static int next(void *ctx)
{
    (void)ctx;
    pulled++;
    return at < zn ? z[at++] : -1;
}

static uint32_t get(const char *kind, int k, uint8_t *to, uint32_t room)
{
    char name[24];
    FILE *fp;
    uint32_t n;

    snprintf(name, sizeof name, "inf%d.%s", k, kind);
    if (!(fp = fopen(name, "rb")))
        return 0xFFFFFFFF;
    n = (uint32_t)fread(to, 1, room, fp);
    fclose(fp);
    remove(name);
    return n;
}

/* all of it in pieces of @piece: the length, or INF_* */
static long all(struct inflate *i, uint32_t piece)
{
    uint32_t n = 0;

    at = pulled = 0;
    inflate_init(i, next, 0);
    for (;;) {
        uint32_t room = piece < sizeof out - 100 - n ? piece : (uint32_t)sizeof out - 100 - n;
        int k;

        if (!room)
            return n;                   /* more than any of ours: as the planner stops a file too long */
        out[n + room] = 0xA5;
        k = inflate_read(i, out + n, room);
        CHECK_EQ(out[n + room], 0xA5);
        CHECK(k <= (int)room);
        if (k < 0) {
            CHECK_EQ(inflate_read(i, out, 1), k);   /* said again */
            return k;
        }
        if (!k)
            return n;
        n += (uint32_t)k;
    }
}

int main(void)
{
    static struct inflate i;
    static const uint32_t pieces[] = { 1, 7, 333, 65536, sizeof out };
    FILE *fp = popen("python3 -", "w");
    uint32_t seed = 1;

    CHECK(fp != 0);
    fputs(make, fp);
    CHECK_EQ(pclose(fp), 0);
    for (int k = 0; k < 144; k++) {
        zn = get("z", k, z, sizeof z);
        dn = get("d", k, d, sizeof d);
        CHECK(zn != 0xFFFFFFFF && dn != 0xFFFFFFFF);
        for (int p = 0; p < 5; p++) {
            if (p < 2 && dn > 100000 && k % 16)
                continue;
            CHECK_EQ(all(&i, pieces[p]), dn);
            CHECK(!memcmp(out, d, dn));
        }
        /* cut anywhere: the input's end said, what came before right */
        for (int c = 0; c < 12; c++) {
            uint32_t whole = zn;
            long r;

            seed = seed * 1103515245u + 12345;
            zn = (seed >> 8) % (whole > 6 ? whole - 5 : 1);
            r = all(&i, 65536);
            CHECK(r == INF_INPUT || r == (long)dn);
            CHECK(!memcmp(out, d, i.total < dn ? i.total : dn));
            zn = whole;
        }
        /* a byte changed: some end, nothing outside */
        for (int c = 0; c < 12; c++) {
            uint32_t w;
            uint8_t was;

            seed = seed * 1103515245u + 12345;
            w = (seed >> 8) % zn;
            was = z[w];
            z[w] ^= (uint8_t)(1u << (seed >> 5 & 7));
            all(&i, 4096);
            CHECK(pulled <= zn + 1);
            z[w] = was;
        }
    }
    /* noise behind a right head */
    for (int c = 0; c < 3000; c++) {
        zn = 300;
        z[0] = 0x78, z[1] = 0x9C;
        for (uint32_t w = 2; w < zn; w++) {
            seed = seed * 1103515245u + 12345;
            z[w] = (uint8_t)(seed >> 16);
        }
        all(&i, 5000);
        CHECK(pulled <= zn + 1);
    }
    return check_done("test_inflate");
}

/* Stand-ins for shackbox-modes' bug report builder (shackbox_bugreport.h:
 * sbx_bug_*) and its FAT32 boot sector reader (shackbox_cardcheck.h:
 * sbx_cardck_fat32), for the simulator, which links no Rust library
 * (sim.mk takes every .c file in sim/). The bug report keeps the bundle's
 * layout (the magic first line, "[name]" sections, a line each) so that
 * SET > SD Card > Bug report can be looked at; it does NOT redact: it
 * keeps no setting's value at all ("key: -") and the simulator has no
 * secrets. The card check reads no boot sector: every card is "not
 * checked" here. It is not the library: the real answers come from the
 * radio's build. */
#include <stdint.h>
#include <string.h>
#include "shackbox_bugreport.h"
#include "shackbox_cardcheck.h"

static void put(struct sbx_bug *b, const void *p, int len)
{
    if (!b->ok || len < 0 || len > b->cap - b->n) {
        b->ok = 0;
        return;
    }
    memcpy(b->buf + b->n, p, (size_t)len);
    b->n += len;
}

void sbx_bug_begin(struct sbx_bug *b, uint8_t *buf, int cap, const struct sbx_bug_secrets *sec)
{
    static const char magic[] = "SHACKBOX-BUGREPORT 1\n";

    b->buf = buf;
    b->cap = buf && cap > 0 ? cap : 0;
    b->n = 0;
    b->ok = 1;
    b->sec = sec;
    put(b, magic, (int)sizeof magic - 1);
}

void sbx_bug_section(struct sbx_bug *b, const uint8_t *name, int len)
{
    put(b, "[", 1);
    put(b, name, len);
    put(b, "]\n", 2);
}

void sbx_bug_info(struct sbx_bug *b, const uint8_t *line, int len)
{
    put(b, line, len);
    put(b, "\n", 1);
}

void sbx_bug_setting(struct sbx_bug *b, const uint8_t *key, int klen, const uint8_t *value, int vlen)
{
    (void)value;
    (void)vlen;
    put(b, key, klen);
    put(b, ": -\n", 4);
}

void sbx_bug_log(struct sbx_bug *b, const uint8_t *line, int len)
{
    put(b, line, len);
    put(b, "\n", 1);
}

int sbx_bug_finish(const struct sbx_bug *b)
{
    return b->ok ? b->n : -1;
}

int sbx_cardck_fat32(const uint8_t *boot512, const uint8_t *fsinfo512, struct sbx_cardck_fat *out)
{
    (void)boot512;
    (void)fsinfo512;
    memset(out, 0, sizeof *out);
    return -SBX_CARDCK_FAT_E_SIGNATURE;
}

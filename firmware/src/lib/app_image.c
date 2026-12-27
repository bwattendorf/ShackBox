/* ShackBox apps' images: see app_image.h */
#include "app_image.h"
#include "lib.h"
#include "remote.h"
#include "sd_paths.h"
#include "sdk_version.h"

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* @p's @max + 1 bytes as text: 1 to @max printable characters, then NULs
 * only; copied to @out. 0 if not. */
static int text_in(const uint8_t *p, char *out, int max)
{
    int n = 0;

    while (n <= max && p[n])
        n++;
    if (n == 0 || n > max)
        return 0;
    for (int i = 0; i < n; i++)
        if (p[i] < ' ' || p[i] > '~')
            return 0;
    for (int i = n; i <= max; i++)
        if (p[i])
            return 0;
    memcpy(out, p, (unsigned)n);
    out[n] = 0;
    return 1;
}

/* the SDK block at @p into @out: 0, or what is wrong with it. None there
 * (zeros) is one of our own apps, or an older file: good */
static const char *sdk_in(const uint8_t *p, uint32_t flags, struct app_info *out)
{
    int i = 0;

    memset(out->maker, 0, sizeof out->maker);
    out->sdk_major = out->sdk_minor = 0;
    while (i < SDK_BLOCK_SIZE && !p[i])
        i++;
    if (i == SDK_BLOCK_SIZE)
        return 0;
    if (memcmp(p, SDK_MAGIC, 8) || crc32(p, SDK_BLOCK_SIZE - 4) != le32(p + SDK_BLOCK_SIZE - 4) ||
        !text_in(p + 12, out->maker, SDK_MAKER_MAX))
        return "SDK block damaged";
    out->sdk_major = (uint16_t)(p[8] | p[9] << 8);
    out->sdk_minor = (uint16_t)(p[10] | p[11] << 8);
    if (out->sdk_major > SDK_MAJOR || (out->sdk_major == SDK_MAJOR && out->sdk_minor > SDK_MINOR))
        return "needs a newer ShackBox";
    if (out->sdk_major < SDK_OLDEST_MAJOR)
        return "too old for this ShackBox: get a newer one";
    if (flags & APP_F_TX)
        return "an SDK app is receive only";
    return 0;
}

const char *app_image_check(const uint8_t *head, uint32_t file_size, uint32_t limit,
                            struct app_info *out)
{
    const uint8_t *b = head + APP_BLOCK_AT;
    const char *why = check_head(head, file_size, limit);
    uint32_t flags;

    if (why)
        return why;
    if (memcmp(b, APP_MAGIC, 8))
        return "not a ShackBox app (no app block)";
    if (crc32(b, APP_BLOCK_SIZE - 4) != le32(b + APP_BLOCK_SIZE - 4))
        return "app block damaged";
    if (!text_in(b + 8, out->name, APP_TEXT_MAX) || !text_in(b + 24, out->version, APP_TEXT_MAX))
        return "app name or version not readable";
    flags = le32(b + 40);
    if (flags & ~APP_F_KNOWN)
        return "made for a newer ShackBox";
    if ((why = sdk_in(head + SDK_BLOCK_AT, flags, out)))
        return why;
    out->flags = flags;
    out->knows = le32(head + APP_KNOWS_AT);
    out->load = le32(head + 12);
    out->size = le32(head + 16);
    out->entry = le32(head + 20);
    out->image_crc = le32(head + 24);
    return 0;
}

int app_image_name_ok(const char *name)
{
    int n = 0;

    while (n < 9 && name[n] && name[n] != '.') {
        char c = name[n];

        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return 0;
        n++;
    }
    if (n == 0 || n > 8 || strcmp(name + n, ".BIN"))
        return 0;
    return strcmp(name, SDP_APP) && strcmp(name, SDP_BOOT);
}

static int text_out(uint8_t *p, const char *s, unsigned max)
{
    unsigned n = strlen(s);

    if (n == 0 || n > max)
        return -1;
    for (unsigned i = 0; i < n; i++)
        if (s[i] < ' ' || s[i] > '~')
            return -1;
    memset(p, 0, max + 1);
    memcpy(p, s, n);
    return 0;
}

int app_block_make(uint8_t *out, const char *name, const char *version, uint32_t flags)
{
    memset(out, 0, APP_BLOCK_SIZE);
    memcpy(out, APP_MAGIC, 8);
    if (text_out(out + 8, name, APP_TEXT_MAX) || text_out(out + 24, version, APP_TEXT_MAX))
        return -1;
    put32(out + 40, flags);
    put32(out + 44, crc32(out, APP_BLOCK_SIZE - 4));
    return 0;
}

int sdk_block_make(uint8_t *out, const char *maker, int major, int minor)
{
    memset(out, 0, SDK_BLOCK_SIZE);
    memcpy(out, SDK_MAGIC, 8);
    out[8] = (uint8_t)major;
    out[9] = (uint8_t)(major >> 8);
    out[10] = (uint8_t)minor;
    out[11] = (uint8_t)(minor >> 8);
    if (text_out(out + 12, maker, SDK_MAKER_MAX))
        return -1;
    put32(out + 44, crc32(out, SDK_BLOCK_SIZE - 4));
    return 0;
}

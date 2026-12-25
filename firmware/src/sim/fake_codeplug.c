/* A stand-in for shackbox-modes' code plug reader (shackbox_codeplug.h:
 * sbx_cp_*), for the simulator, which links no Rust library (sim.mk takes
 * every .c file in sim/). It opens nothing: a CODEPLUG.BIN on the
 * simulator's card is refused as unreadable, so the pages show the "no
 * code plug" and refusal texts; every lookup finds nothing. The real
 * answers come from the radio's build (and the host tests, which link the
 * library). */
#include <stdint.h>
#include "shackbox_codeplug.h"

uint32_t sbx_cp_size(void)
{
    return 16;
}

int sbx_cp_open(void *mem, uint32_t len, sbx_cp_read_fn read, void *ctx)
{
    (void)len;
    (void)read;
    (void)ctx;
    return mem ? SBX_CP_BAD_READ : SBX_CP_NULL;
}

int sbx_cp_verify(void *mem)
{
    (void)mem;
    return SBX_CP_NOT_OPEN;
}

void sbx_cp_done(void *mem)
{
    (void)mem;
}

uint32_t sbx_cp_count(void *mem, uint32_t section)
{
    (void)mem;
    (void)section;
    return 0;
}

uint32_t sbx_cp_reads(void *mem)
{
    (void)mem;
    return 0;
}

int sbx_cp_channel(void *mem, uint16_t ch, struct sbx_cp_channel *out)
{
    (void)mem, (void)ch, (void)out;
    return SBX_CP_NOT_OPEN;
}

int sbx_cp_channel_at(void *mem, uint32_t i, struct sbx_cp_channel *out)
{
    (void)mem, (void)i, (void)out;
    return SBX_CP_NOT_OPEN;
}

int sbx_cp_zone(void *mem, uint32_t i, struct sbx_cp_zone *out)
{
    (void)mem, (void)i, (void)out;
    return SBX_CP_NOT_OPEN;
}

int sbx_cp_zone_channel(void *mem, const struct sbx_cp_zone *z, uint16_t k)
{
    (void)mem, (void)z, (void)k;
    return SBX_CP_NOT_OPEN;
}

int sbx_cp_dest(void *mem, uint8_t mode, uint8_t kind, uint32_t id, struct sbx_cp_dest *out)
{
    (void)mem, (void)mode, (void)kind, (void)id, (void)out;
    return SBX_CP_NOT_OPEN;
}

int sbx_cp_person_by_id(void *mem, uint8_t kind, uint32_t id, struct sbx_cp_person *out)
{
    (void)mem, (void)kind, (void)id, (void)out;
    return SBX_CP_NOT_OPEN;
}

int sbx_cp_person_by_call(void *mem, const char *call, struct sbx_cp_person *out)
{
    (void)mem, (void)call, (void)out;
    return SBX_CP_NOT_OPEN;
}

int sbx_cp_people_by_call(void *mem, const char *prefix, uint32_t skip, struct sbx_cp_person *out, uint32_t max)
{
    (void)mem, (void)prefix, (void)skip, (void)out, (void)max;
    return SBX_CP_NOT_OPEN;
}

int sbx_cp_site(void *mem, const char *call, struct sbx_cp_site *out)
{
    (void)mem, (void)call, (void)out;
    return SBX_CP_NOT_OPEN;
}

int sbx_cp_site_channel(void *mem, const struct sbx_cp_site *site, uint16_t k)
{
    (void)mem, (void)site, (void)k;
    return SBX_CP_NOT_OPEN;
}

int sbx_cp_near(void *mem, int32_t lat_e6, int32_t lon_e6, int32_t ring, struct sbx_cp_near *out, uint32_t max)
{
    (void)mem, (void)lat_e6, (void)lon_e6, (void)ring, (void)out, (void)max;
    return SBX_CP_NOT_OPEN;
}

const char *sbx_cp_bad_text(int code)
{
    switch (code) {
    case SBX_CP_BAD_READ:     return "card read error";
    case SBX_CP_BAD_MAGIC:    return "not a code plug file";
    case SBX_CP_BAD_VERSION:  return "code plug from a newer builder";
    case SBX_CP_BAD_GEOMETRY: return "code plug damaged (sizes)";
    case SBX_CP_BAD_CRC:      return "code plug damaged (CRC)";
    default:                  return "";
    }
}

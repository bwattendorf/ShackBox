/* The heap's part after BOOT.BIN: see boot_gap.h */
#include "board.h"
#include "boot_gap.h"

#define LDR_PC(rd)  (0xE59F0000u | (uint32_t)(rd) << 12)   /* ldr rd, [pc, #+imm12] */
#define RD_SP       13

/* the word that instruction @i (a word index) loads, if it is "ldr @rd,
 * [pc, #imm]": 1 and the word in @v; 0 if it is anything else */
static int literal(const uint32_t *boot, int i, int rd, uint32_t *v)
{
    uint32_t w = boot[i], off = 8 + (w & 0xFFFu);         /* bytes from instruction i */

    if ((w & 0xFFFFF000u) != LDR_PC(rd) || (off & 3))
        return 0;
    *v = boot[i + off / 4];                                 /* at most 4 KB on */
    return 1;
}

uint32_t boot_gap_boot_end(const uint32_t *boot)
{
    uint32_t sp, start, end;

    if (!literal(boot, 0, RD_SP, &sp) || !literal(boot, 1, 1, &start) || !literal(boot, 2, 2, &end))
        return 0;
    if (sp != RAM_TOP || start <= RAM_BOOT || (start & 3) || end < start || end > RAM_FB)
        return 0;
    return end;
}

int boot_gap_usable(const uint32_t *boot, uint32_t gap_start, uint32_t gap_end,
                    uint32_t *boot_end, const char **why)
{
    uint32_t end = boot_gap_boot_end(boot);

    *boot_end = end;
    /* inside BOOT.BIN's megabyte: mapped cached (lib/mmu.c) as APP.BIN's RAM
     * is, not the frame buffer's uncached one */
    if (gap_start < RAM_BOOT || gap_end > RAM_FB || gap_end <= gap_start) {
        *why = "its place is outside BOOT.BIN's megabyte";
        return 0;
    }
    if (!end) {
        *why = "BOOT.BIN in RAM is not one it knows";
        return 0;
    }
    if (end > gap_start) {
        *why = "BOOT.BIN in RAM ends past its start";
        return 0;
    }
    *why = "";
    return 1;
}

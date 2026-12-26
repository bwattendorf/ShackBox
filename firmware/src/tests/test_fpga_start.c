/* The start on the FPGA design chosen (app/fpga_start.c) with an FPGA that
 * does not take the image given: dsp_start then goes on with the image
 * flash's, stock's, and says DSP_OK. Nothing of ours may be believed then:
 * not radio_fpga_ours (our formats), not the release's trust, not the
 * label; and stock's is not held back either. The choice between the two
 * images is dsp.c's own (drivers/fpga_either.h), the FPGA and the hash
 * test-made; tx_guard.c and fpga_choice.c are the radio's. */
#include "host.h"
#include "lib.h"
#include "../drivers/tx_guard.c"
#include "../app/fpga_choice.c"
#include "../drivers/fpga_either.h"
#include "../app/fpga_start.c"

int radio_fpga_ours;

static int names_release(const char *s)
{
    for (; *s; s++)
        if (!strncmp(s, "release", 7))
            return 1;
    return 0;
}

/* the image: the release's if its hash is asked and @is_release */
static uint8_t mem[16];
static struct dsp_image card = { mem, TXG_RELEASE_FPGA_SIZE }, flash_prog;
static int present, readable, is_release, carried_ok;
static int takes_ours, takes_flash, prog_ok;    /* the FPGA's DONE; the SHARC's program */
static int running, starts, told;       /* 0 nothing, 1 the flash's, 2 the card's */

const struct dsp_image *dsp_files_ours(void) { return readable ? &card : 0; }
int dsp_files_ours_present(void) { return present; }
const char *dsp_error(int e) { return "error"; }
int tx_enable_fpga_carried(int c) { return c && carried_ok && tx_guard_test_fpga_allow(1); }
void sha256(const void *p, uint32_t n, uint8_t out[32])
{
    static const char pin[] = TXG_RELEASE_FPGA_SHA256;

    for (int i = 0; i < 32; i++) {
        int a = pin[2 * i], b = pin[2 * i + 1];

        out[i] = (uint8_t)((a <= '9' ? a - '0' : a - 'a' + 10) << 4 | (b <= '9' ? b - '0' : b - 'a' + 10));
    }
    if (!is_release)
        out[31] ^= 1;
}

static int config(uint32_t *n, const struct dsp_image *img)
{
    *n = 100;
    /* our design is never tried but refused first (tx_guard.h) */
    if (img)
        CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_REFUSED);
    if (!(img ? takes_ours : takes_flash))
        return -1;
    running = img ? 2 : 1;
    return DSP_OK;
}

static void fell(int e, uint32_t n) { told++; }

int dsp_start(const struct dsp_image *fpga, const struct dsp_image *prog, int *given)
{
    uint32_t n;
    int e;

    starts++;
    running = 0;
    e = fpga_either(config, fpga, &n, given, fell);
    return e == DSP_OK && !prog_ok ? -2 : e;
}

int main(void)
{
    for (int k = 0; k < 512; k++) {
        const char *note = "?";
        int choice = k & 1 ? FPGA_OURS : FPGA_STOCK, ours, e;

        present = k >> 1 & 1, readable = present && (k >> 2 & 1), is_release = k >> 3 & 1;
        takes_ours = k >> 4 & 1, takes_flash = k >> 5 & 1, prog_ok = k >> 6 & 1, carried_ok = k >> 7 & 1;
        starts = told = 0;
        tx_guard_init();
        radio_fpga_ours = 1;            /* whatever an earlier start left */
        e = fpga_start(choice, 0, &flash_prog, k >> 8 & 1, &note);
        ours = e == DSP_OK && running == 2;
        CHECK_EQ(radio_fpga_ours, ours);
        CHECK_EQ(ours, choice == FPGA_OURS && readable && takes_ours && prog_ok);
        if (ours)
            CHECK_EQ(tx_guard_test_fpga_state(), is_release ? TXG_FPGA_RELEASE :
                     (k >> 8 & 1) && carried_ok ? TXG_FPGA_ALLOWED : TXG_FPGA_REFUSED);
        else
            CHECK_EQ(tx_guard_test_fpga_state(), TXG_FPGA_STOCK);
        /* the radio comes up on whatever can run, started once more at most,
           and not again when stock's runs already */
        CHECK_EQ(e == DSP_OK, prog_ok && (ours || takes_flash));
        CHECK_EQ(starts, choice == FPGA_OURS && readable && !(prog_ok && (takes_ours || takes_flash)) ? 2 : 1);
        if (choice == FPGA_OURS && present && !ours) {
            CHECK(note != 0);           /* the operator is told */
            CHECK(note && !names_release(note));
        }
    }
    return check_done("test_fpga_start");
}

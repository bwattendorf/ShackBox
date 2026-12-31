/* SET > Function > FPGA: see fpga_choice.h. No hardware here. */
#include "fpga_choice.h"
#include "settings.h"
#include "sha256.h"
#include "tx_guard.h"

_Static_assert(FPGA_CHOICE_DEFAULT == FPGA_CHOICE_OURS, "the default is ShackBox's FPGA");

int fpga_choice_decode(uint8_t saved)
{
    return saved == FPGA_CHOICE_OURS ? FPGA_OURS : FPGA_STOCK;
}

uint8_t fpga_choice_encode(int choice)
{
    return choice == FPGA_OURS ? FPGA_CHOICE_OURS : 0;
}

int fpga_choice_is_release(const void *data, uint32_t size)
{
    uint8_t sha[32];

    if (!data || !tx_guard_release_fpga_size(size))
        return 0;                       /* not hashed: not it */
    sha256(data, size, sha);
    return tx_guard_is_release_fpga(size, sha);
}

int fpga_choice_started_release(const void *data, uint32_t size, int before)
{
    uint8_t sha[32];

    if (!before || !data || !tx_guard_release_fpga_size(size))
        return 0;
    sha256(data, size, sha);
    return tx_guard_release_fpga(size, sha);
}

const char *fpga_choice_name(int which, int release)
{
    return which != FPGA_OURS ? "Stock" : release ? "ShackBox" : "ShackBox (test)";
}

int fpga_choice_try(int choice, int file)
{
    return choice == FPGA_OURS && file;
}

int fpga_choice_start(int choice, int file, int ours_ok, int release, const char **note)
{
    *note = 0;
    if (choice != FPGA_OURS)
        return FPGA_STOCK;              /* FPGATEST.BIN or not: the setting says stock's */
    if (!file) {
        *note = "FPGA: ShackBox (test) chosen, but FPGATEST.BIN is not on the card: "
                "running stock's FPGA";
        return FPGA_STOCK;
    }
    if (!ours_ok) {
        *note = release ? "FPGA: ShackBox did not start (FPGATEST.BIN): running stock's FPGA"
                        : "FPGA: ShackBox (test) did not start (FPGATEST.BIN): running stock's FPGA";
        return FPGA_STOCK;
    }
    if (release)
        return FPGA_OURS;               /* the release's design: nothing to allow, nothing to say */
    *note = "FPGA: running ShackBox (test). Transmit is refused until you allow it: "
            "SET > Function > TX on Test FPGA";
    return FPGA_OURS;
}

int fpga_choice_toggle(uint8_t *saved)
{
    int to = fpga_choice_decode(*saved) == FPGA_OURS ? FPGA_STOCK : FPGA_OURS;

    *saved = fpga_choice_encode(to);
    return to;
}

const char *fpga_choice_prompt(int chosen, int running, int file, int release, int *restart)
{
    *restart = 0;
    if (chosen == FPGA_OURS && !file)
        return "FPGA: ShackBox (test)\nFPGATEST.BIN is not on the card:\nstock's FPGA keeps running";
    if (chosen == running)
        return chosen != FPGA_OURS ? "FPGA: Stock\nalready running"
               : release ? "FPGA: ShackBox\nalready running" : "FPGA: ShackBox (test)\nalready running";
    *restart = 1;
    return chosen != FPGA_OURS ? "FPGA: Stock\ntakes effect at the next start.\nRestart now?"
           : release ? "FPGA: ShackBox\ntakes effect at the next start.\nRestart now?"
                     : "FPGA: ShackBox (test)\ntakes effect at the next start.\nRestart now?";
}

const char *fpga_choice_running_text(int running, int chosen, int file, int release)
{
    if (running == FPGA_OURS)
        return chosen == FPGA_OURS ? fpga_choice_name(FPGA_OURS, release) : "ShackBox, to restart";
    if (chosen != FPGA_OURS)
        return "Stock";
    return file ? "Stock, to restart" : "Stock, no FPGATEST.BIN";
}

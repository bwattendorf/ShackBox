/* SET > Function > FPGA: see fpga_choice.h. No hardware here. */
#include "fpga_choice.h"
#include "settings.h"

_Static_assert(FPGA_CHOICE_DEFAULT == FPGA_CHOICE_OURS, "the default is Open705's FPGA");

int fpga_choice_decode(uint8_t saved)
{
    return saved == FPGA_CHOICE_OURS ? FPGA_OURS : FPGA_STOCK;
}

uint8_t fpga_choice_encode(int choice)
{
    return choice == FPGA_OURS ? FPGA_CHOICE_OURS : 0;
}

const char *fpga_choice_name(int which)
{
    return which == FPGA_OURS ? "Open705 (test)" : "Stock";
}

int fpga_choice_try(int choice, int file)
{
    return choice == FPGA_OURS && file;
}

int fpga_choice_start(int choice, int file, int ours_ok, const char **note)
{
    *note = 0;
    if (choice != FPGA_OURS)
        return FPGA_STOCK;              /* FPGATEST.BIN or not: the setting says stock's */
    if (!file) {
        *note = "FPGA: Open705 (test) chosen, but FPGATEST.BIN is not on the card: "
                "running stock's FPGA";
        return FPGA_STOCK;
    }
    if (!ours_ok) {
        *note = "FPGA: Open705 (test) did not start (FPGATEST.BIN): running stock's FPGA";
        return FPGA_STOCK;
    }
    *note = "FPGA: running Open705 (test). Transmit is refused until you allow it: "
            "SET > Function > TX on Test FPGA";
    return FPGA_OURS;
}

int fpga_choice_toggle(uint8_t *saved)
{
    int to = fpga_choice_decode(*saved) == FPGA_OURS ? FPGA_STOCK : FPGA_OURS;

    *saved = fpga_choice_encode(to);
    return to;
}

const char *fpga_choice_prompt(int chosen, int running, int file, int *restart)
{
    *restart = 0;
    if (chosen == FPGA_OURS && !file)
        return "FPGA: Open705 (test)\nFPGATEST.BIN is not on the card:\nstock's FPGA keeps running";
    if (chosen == running)
        return chosen == FPGA_OURS ? "FPGA: Open705 (test)\nalready running" : "FPGA: Stock\nalready running";
    *restart = 1;
    return chosen == FPGA_OURS ? "FPGA: Open705 (test)\ntakes effect at the next start.\nRestart now?"
                               : "FPGA: Stock\ntakes effect at the next start.\nRestart now?";
}

const char *fpga_choice_running_text(int running, int chosen, int file)
{
    if (running == FPGA_OURS)
        return chosen == FPGA_OURS ? "Open705 (test)" : "Open705, to restart";
    if (chosen != FPGA_OURS)
        return "Stock";
    return file ? "Stock, to restart" : "Stock, no FPGATEST.BIN";
}

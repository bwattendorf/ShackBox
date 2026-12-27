/* The radio's start on the FPGA design chosen: see fpga_start.h */
#define LOG_TAG "main"
#include "dsp_files.h"
#include "fpga_choice.h"
#include "fpga_start.h"
#include "log.h"
#include "radio.h"
#include "tx_enable.h"
#include "tx_guard.h"

int fpga_start(int choice, const struct dsp_image *stock, const struct dsp_image *prog, int carried,
               const char **note)
{
    const struct dsp_image *ours = dsp_files_ours();
    int file = dsp_files_ours_present(), ok = 0;
    int release = 0;                    /* the image loaded is the release's */
    int given = 0;                      /* the FPGA took it */
    int e = -1;                         /* not started yet */

    radio_fpga_ours = 0;
    if (fpga_choice_try(choice, file)) {
        tx_guard_test_fpga(1);
        if (ours) {                     /* read (not too big, no card error) */
            release = fpga_choice_is_release(ours->data, ours->size);
            e = dsp_start(ours, prog, &given);
        }
        ok = e == DSP_OK && given;
        if (!ok) {
            LOGW("ShackBox's FPGA (FPGATEST.BIN) did not start: %s; stock's",
                 !ours ? "not read" : e == DSP_OK ? "the FPGA did not take it" : dsp_error(e));
            tx_guard_test_fpga(0);
        } else {
            radio_fpga_ours = 1;
            if ((release = fpga_choice_started_release(ours->data, ours->size, release)))
                LOGI("started on ShackBox's FPGA (FPGATEST.BIN), the release's design");
            else if (tx_enable_fpga_carried(carried))
                LOGW("transmit on ShackBox's test FPGA allowed, as the operator allowed it in ShackBox");
            else
                LOGI("started on ShackBox's FPGA (FPGATEST.BIN); transmit refused until allowed");
        }
    } else if (file) {
        LOGI("FPGATEST.BIN on the card, not used: SET > Function > FPGA is Stock");
    }
    if (fpga_choice_start(choice, file, ok, release, note) == FPGA_STOCK && e != DSP_OK)
        e = dsp_start(stock, prog, &given);
    if (*note)
        LOGW("%s", *note);
    return e;
}

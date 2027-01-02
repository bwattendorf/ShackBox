/* see kit_batt.h. The words in English: an app with a screen of its own has
 * neither ShackBox's fonts nor its translations (as kit_knob_box.c) */
#define LOG_TAG "app"
#include "kit_batt.h"
#include "../../app/batt_low.h"
#include "../../ui/str_id.h"
#include "log.h"

int kit_batt_second(int mv, int transmitting, const char **say)
{
    static struct batt_low batt;

    switch (batt_low_step(&batt, mv, transmitting)) {
    case BATT_WARN:
        LOGW("battery low: %d mV", mv);
        *say = STR_LOWBATT_WARN_EN;
        return 0;
    case BATT_CLEAR:
        LOGI("battery no longer low: %d mV", mv);
        return 0;
    case BATT_OFF:
        LOGE("battery %d mV: switching off before it is too low to run", mv);
        *say = STR_LOWBATT_OFF_EN;
        return 1;
    default:
        return 0;
    }
}

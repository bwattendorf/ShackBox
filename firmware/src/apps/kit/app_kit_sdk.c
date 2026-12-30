/* The kit of the SDK's apps (docs/SDK_PLAN.md, tools/make_sdk.py): a page
 * app's kit, receive only. ShackBox's Transmit switch is not taken over, so
 * it is OFF for as long as the app runs, and the microphone's PTT does
 * nothing in it. ShackBox has it again as it was when the app ends. */
#define APP_KIT_RX_ONLY
#include "app_kit_big.c"

/* xPack's GCC, which the SDK fetches, has unwind tables in its own library
 * (a 64-bit division) and its maths: without these they bring in the C++
 * unwinder, which wants abort() (app_kit.c has the first, pr0). Never
 * called: nothing here throws. */
void __aeabi_unwind_cpp_pr1(void) __attribute__((weak));
void __aeabi_unwind_cpp_pr1(void)
{
}

void __aeabi_unwind_cpp_pr2(void) __attribute__((weak));
void __aeabi_unwind_cpp_pr2(void)
{
}

void abort(void) __attribute__((weak, noreturn));
void abort(void)
{
    for (;;)
        ;
}

/* the C library's maths (sqrtf, log10f, fmod) notes an error here; an app
 * has no C runtime to hold it (modes/fdv_port.c, the same for FREEDV.BIN) */
int *__errno(void);
int *__errno(void)
{
    static int e;

    return &e;
}

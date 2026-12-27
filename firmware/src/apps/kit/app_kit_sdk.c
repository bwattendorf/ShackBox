/* The kit of the SDK's apps (docs/SDK_PLAN.md, tools/make_sdk.py): a page
 * app's kit, receive only. ShackBox's Transmit switch is not taken over, so
 * it is OFF for as long as the app runs, and the microphone's PTT does
 * nothing in it. ShackBox has it again as it was when the app ends. */
#define APP_KIT_RX_ONLY
#include "app_kit_big.c"

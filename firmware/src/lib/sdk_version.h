/* The SDK version (docs/SDK_PLAN.md "The version rule"): what a card app
 * and the ShackBox that starts it agree on: how BOOT.BIN starts an app, the
 * hand-over and the launch block, the RAM map, the settings file, the DSP
 * program's words. Not the kit's functions: an app carries its kit.
 *
 * Minor up: ShackBox gives apps something more; an app for 1.0 runs on 1.3.
 * Major up: an app from before no longer works; SDK_OLDEST_MAJOR then says
 * how far back this ShackBox still starts them. tools/mkboot.py and the
 * SDK's sdk.py write it into the app's header (lib/app_image.h). */
#ifndef SDK_VERSION_H
#define SDK_VERSION_H

#define SDK_MAJOR 1
#define SDK_MINOR 0
#define SDK_OLDEST_MAJOR 1

#endif

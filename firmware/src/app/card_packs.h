/* Load the font and icon packs from the card at start, through the pack
 * gate (fs/pack_card.h, docs/SD_LAYOUT.md "Pack manifests"). The remote
 * task (the card's owner) calls card_packs_start() once, after the card is
 * open and after lang_card_load (so a translation's own font wins over a
 * UI font pack). Nothing here ever stops the start: a missing, bad, wrong
 * or oversize pack, no heap and a card error all leave the built-in
 * default in use, with one log line.
 *
 * Fonts (\SHACKBOX\FONTS, PACK.TXT KIND=fonts + UI.FNT, the SBXFONT1 file
 * ui/lang_font.h): when there is a whole fonts manifest and a UI.FNT that
 * lfont can make, its faces are made the built-in text fonts' fallback
 * (extra glyph coverage; the built-in Latin faces stay primary), kept for
 * good. Off (built-in only) when settings pad_j12[1] != 0, or when a
 * translation already attached its own font.
 *
 * Icons (\SHACKBOX\ICONS\<name>, a subfolder each with PACK.TXT
 * KIND=icons): every subfolder is checked and the valid icon packs are
 * listed (their names, up to CPACK_ICONS_MAX) and logged, so the operator
 * and the log know what is installed and recognised. Drawing an icon from
 * a pack's images is the next step (the icons are drawn shapes today):
 * this release recognises and lists the packs; it does not render them,
 * and pad_j12[0] (the chosen pack) is left for that step. */
#ifndef CARD_PACKS_H
#define CARD_PACKS_H

#include <stdint.h>
#include "pack.h"
#include "settings.h"

#define CPACK_ICONS_MAX  8              /* valid icon packs listed; more are not */
#define CPACK_NAME_MAX   12             /* an ICONS subfolder's 8.3 name */

enum {                                  /* a kind's outcome at start */
    CPACK_OFF,                          /* turned off by the setting */
    CPACK_NONE,                         /* no pack on the card (built-in) */
    CPACK_BAD,                          /* a pack there, not usable (built-in kept) */
    CPACK_ON,                           /* a valid pack in use (fonts) or listed (icons) */
};

/* At start, the remote task. @fonts and @icons are the \SHACKBOX\FONTS and
 * \SHACKBOX\ICONS folder clusters, or 0 if the folder is not on the card. */
void card_packs_start(const struct settings *s, uint32_t fonts, uint32_t icons);

int card_packs_fonts_state(void);       /* CPACK_* */
int card_packs_icons_state(void);       /* CPACK_* */

/* the valid icon packs found: the count, and the i-th one's name
 * ("" past the last). For a later icon renderer and a SET row. */
int card_packs_icons_found(void);
const char *card_packs_icon_name(int i);

#endif

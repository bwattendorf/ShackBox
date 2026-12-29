/* The SD card's start-up check, on the radio (card_boot.c): card_check.c
 * on the card as the remote task has it open, once at the start (main.c
 * card_ready, before anything writes the card). It only reads. A fake
 * or an unreadable card: a W line in the log and card_boot_note for the
 * gui task to show (once, radio_ui_toast); a good card: an I line. */
#ifndef CARD_BOOT_H
#define CARD_BOOT_H

void card_boot_check(void);             /* the remote task */
extern volatile int card_boot_bad;      /* 1: a fake or unreadable card, kept (SET > System Check) */
extern const char *volatile card_boot_note;     /* the gui task shows it, then sets it 0 */

#endif

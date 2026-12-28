/* The BBS's message files on the card (bbs_card.c): \SHACKBOX\BBS\ and
 * an older card's \IC-705\BBS\ (sd_paths.h), one file a message, in
 * bbs_msg.h's format. Only the task that owns the card (the remote task:
 * bbs_card_poll in bbs.c, from main.c's card_poll) calls these; @ic705 is
 * \IC-705's first cluster (ic705_dir), 0 for no card. @buf is a file's
 * room, 4-byte aligned, BBS_FILE_MAX bytes. */
#ifndef BBS_CARD_H
#define BBS_CARD_H

#include <stdint.h>
#include "bbs_msg.h"

#define BBS_SCAN 64                     /* files looked at: the newest (highest numbers) */

/* each message file read, lowest number first, to @put (its number set
 * from the name), from both folders (a number in both: the new folder's):
 * the files read, or an E_ code (none: 0, no BBS folder yet is not an
 * error). *@bad counts files skipped (not a message, too big, not read).
 * @tmp is room for one. */
int bbs_card_load(uint32_t ic705, uint8_t *buf, sbx_bbs_msg *tmp,
                  void (*put)(const sbx_bbs_msg *m, void *ctx), void *ctx, int *bad);
/* @m into its file: where it is already (rewritten), else a new one in
 * \SHACKBOX\BBS, or in \IC-705\BBS made as before if the new folder is
 * not there. 0 or an E_ code */
int bbs_card_write(uint32_t ic705, const sbx_bbs_msg *m, uint8_t *buf);
/* message @number's file deleted from both folders: 0 (also when there
 * was none) or an E_ code */
int bbs_card_delete(uint32_t ic705, uint16_t number);
/* the BBS's AUTO limits file (pkt_cfg.h's PKT_CFG_FILE) in the BBS folder:
 * read into @buf (@room, 4-byte aligned, at least 512): its size, or an
 * E_ code (E_NOFILE: none); written from @data (@n bytes, through @buf,
 * BBS_FILE_MAX): 0 or an E_ code */
/* the callers' files in the BBS folder (bbs_game.h's struct bbs_io): those
 * ending in .@ext, by name, into @f (@max): how many; file @name into @buf
 * (@room bytes): its size; written; deleted (0 also if there was none).
 * Or an E_ code */
struct bbs_file;
int bbs_card_files(uint32_t ic705, const char *ext, struct bbs_file *f, int max);
int bbs_card_get(uint32_t ic705, const char *name, uint8_t *buf, uint32_t room);
int bbs_card_put(uint32_t ic705, const char *name, const uint8_t *buf, uint32_t n);
int bbs_card_drop(uint32_t ic705, const char *name);
int bbs_card_cfg_read(uint32_t ic705, uint8_t *buf, uint32_t room);
int bbs_card_cfg_write(uint32_t ic705, const uint8_t *data, int n, uint8_t *buf);

#endif

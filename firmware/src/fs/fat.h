/* fat.c: FAT16/FAT32 on the SD card. Functions return 0 or an E_ code;
 * a directory is given by its first cluster, 0 for the root. */
#ifndef FAT_H
#define FAT_H

#include <stdint.h>

int fat_mount(void);
const char *fat_type(void);             /* "FAT16" or "FAT32" */
int fat_find(const char *name, uint32_t *cluster, uint32_t *size);   /* in the root */
/* @name (8.3) in @dir; a directory if @want_dir */
int fat_find_in(uint32_t dir, const char *name, int want_dir, uint32_t *cluster, uint32_t *size);
/* the same, and the entry's last write (date << 16 | time, FAT's): a file
 * copied over another of its size tells itself apart (CODEPLUG.BIN's
 * check, app/cp_card.c) */
int fat_find_stamp(uint32_t dir, const char *name, int want_dir, uint32_t *cluster, uint32_t *size,
                   uint32_t *stamp);
int fat_load(uint32_t cluster, uint32_t size, uint8_t *dest, uint32_t room);
/* Replace or create file @name in @dir; @date and @time in the FAT format.
 * @data 4-byte aligned. */
int fat_write(uint32_t dir, const char *name, const uint8_t *data, uint32_t size,
              uint16_t date, uint16_t time);
/* @n bytes added at the end of file @name in @dir (made, empty, if there
 * is none): a log's lines. Any alignment; slow (a sector at a time, each
 * read back): for a few kilobytes. */
int fat_append(uint32_t dir, const char *name, const uint8_t *data, uint32_t n, uint16_t date,
               uint16_t time);
/* Delete file @name from @dir; E_NOFILE if there is none. */
int fat_delete(uint32_t dir, const char *name);
/* File @from in @dir renamed @to (8.3), its data where they are: one
 * sector written, so a power cut leaves the old name or the new. E_NOFILE
 * if there is no @from, E_UNUSABLE if a file @to is there already. */
int fat_rename(uint32_t dir, const char *from, const char *to);
/* Directory @name in @dir: made (one cluster), or found if there is one;
 * its first cluster into *@cluster. E_UNUSABLE if a file has the name.
 * A full directory grows by a cluster when a file or a folder is made in
 * it; E_DIRFULL only for FAT16's root and at 65536 entries. */
int fat_mkdir(uint32_t dir, const char *name, uint16_t date, uint16_t time, uint32_t *cluster);
/* The same, but a new directory gets as many clusters (chained, zeroed)
 * as hold @entries entries ("." and ".." counted), FAT_MKDIR_MAX_CLUSTERS
 * at most, one at least: on a card of small clusters (512 bytes, 16
 * entries) a folder of many folders is in one piece. One found is as it is. */
#define FAT_MKDIR_MAX_CLUSTERS 16
int fat_mkdir_n(uint32_t dir, const char *name, uint32_t entries, uint16_t date, uint16_t time,
                uint32_t *cluster);
/* A file written in parts, bigger than RAM holds: fat_stream_add() each
 * part (4-byte aligned; all but the last a whole number of clusters: a
 * multiple of 64 KB is), then fat_stream_end() names it, replacing a file
 * of that name; nothing is a file until then. fat_stream_cancel() gives
 * the clusters back. A failed add or end has already cancelled. */
struct fat_stream {
    uint32_t first, last, size;         /* the chain so far; zeros at the start */
};
int fat_stream_add(struct fat_stream *s, const uint8_t *data, uint32_t n);
int fat_stream_end(struct fat_stream *s, uint32_t dir, const char *name, uint16_t date,
                   uint16_t time);
void fat_stream_cancel(struct fat_stream *s);
/* @r as fat_write(), fat_delete() or fat_stream_end() gave it, for a caller
 * that wants only done or not: E_NOTFREED (the file written or deleted,
 * the old clusters not all given back) is 0, with a W line in the log that
 * a disk check gets the space back; any other @r as it is. */
int fat_done(int r);

/* A file read in parts, not loaded whole (a big one: the ID database):
 * the first sector of each of its clusters into @lba (up to @max), and
 * the sectors per cluster into *spc; the clusters' count, or an E_ code.
 * Byte @o of the file is then in sector lba[o / (512 * spc)] + o / 512 % spc,
 * for sd_read(). */
int fat_map(uint32_t cluster, uint32_t size, uint32_t *lba, int max, uint32_t *spc);
/* A file read a part at a time from any place in it, never loaded whole
 * (the console's "get"): fat_reader_open() with its first cluster and
 * size, then fat_read_at() whole sectors from @offset (a multiple of
 * 512): @n bytes, rounded up to whole sectors in @dest (so @dest has room
 * for that), the last part's tail what the card holds past the end. Parts
 * in order cost one FAT look a cluster; going back starts the chain again.
 * 0, E_TOOBIG if @offset or @n go past the end or @offset is not a sector's
 * start, E_CHAIN if the chain ends before the size, or the card's error. */
struct fat_reader {
    uint32_t first, size;               /* the file */
    uint32_t cluster, index;            /* where it is: the file's index'th cluster */
};
void fat_reader_open(struct fat_reader *r, uint32_t cluster, uint32_t size);
int fat_read_at(struct fat_reader *r, uint32_t offset, uint8_t *dest, uint32_t n);
/* @fn for each entry of @dir */
int fat_dir(uint32_t dir, void (*fn)(const char *name, uint32_t size, int is_dir, void *ctx),
            void *ctx);

/* The volume's size: its data clusters, and the bytes of one (after
 * fat_mount()) */
void fat_size(uint32_t *clusters, uint32_t *cluster_bytes);
/* The free clusters, counted a part at a time (a big card's FAT is
 * megabytes): *@at, the cluster to start at (2 the first time), moves on
 * by at most @n and the free ones among them are added to *@free; all are
 * counted when *@at is past the last (clusters + 1). Reads only; 0 or an
 * E_ code. */
int fat_count_free(uint32_t *at, uint32_t n, uint32_t *free);

#endif

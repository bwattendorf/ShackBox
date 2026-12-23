/* A file of \SHACKBOX\CONFIG (enum sdp_file, sd_paths.h) read whole into
 * a buffer a page lends while it is open (cfg_file.c): the presets, the
 * text macros, the weather and call-lookup caches. The GUI task asks; the
 * remote task, the card's owner, reads it at its next turn into a block
 * of its own and copies it over only if the buffer is still lent, so a
 * page that closes meanwhile loses nothing and is never written into.
 * One file at a time: only one page is open. A page may also have a file
 * written whole (cfg_file_write: the weather cache, WEATHER.BIN, after a
 * good answer, #103 2026-12-23): the remote task copies the lent bytes
 * at its turn and writes the copy; nothing here renames or deletes a
 * file. */
#ifndef CFG_FILE_H
#define CFG_FILE_H

enum {
    CFG_F_NONE,
    CFG_F_BUSY,                         /* asked: the remote task's turn */
    CFG_F_READ,                         /* read: cfg_file_len() bytes in the buffer, NUL after them */
    CFG_F_NOFILE,                       /* none on the card */
    CFG_F_BIG,                          /* the file and its NUL do not fit the buffer, or no heap for the read */
    CFG_F_NOCARD,                       /* no card, or it failed */
    CFG_F_SAVED,                        /* cfg_file_write: written */
    CFG_F_FAILED,                       /* cfg_file_write: not written (card error, no heap) */
};

/* the GUI task: file @sdf (SDF_*) into @buf, @cap bytes with the NUL */
void cfg_file_read(int sdf, char *buf, int cap);
/* the GUI task: @buf[0..@n) written whole as file @sdf; @buf stays lent
 * until the state is no longer CFG_F_BUSY (or cfg_file_cancel) */
void cfg_file_write(int sdf, const char *buf, int n);
int cfg_file_state(void);
int cfg_file_len(void);
void cfg_file_cancel(void);             /* the page closing: the buffer no longer lent */

/* the remote task */
void cfg_file_poll(void);

#endif

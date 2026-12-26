/* JS8's JSC dictionary (js8_dict.c): \IC-705\JS8JSC.BIN, the 262,144 words
 * JS8's compressed text is made of, for the card app JS8.BIN's receiver
 * (js8_rx.c) and sender (js8_tx.c). JS8Core's data (MIT by JS8Core's own
 * statement; its NOTICE asks for a review of third-party rights; how to
 * remove it: docs/JS8.md), so never in the program: without the file
 * JS8 works as before, JSC text shown as "[JSC text: dictionary not
 * loaded]" and only Normal sending text.
 *
 * Whole in RAM, not read from the card as it is needed: a frame received
 * takes 4 to 16 reads all over the file, a message sent 570 to 4,700
 * (docs/JS8.md), and only the remote task may read the card. So the remote
 * task copies the file once, JS8_DICT_CHUNK a turn, into the app's free RAM
 * (js8_dict_lend: beside the receiver's biggest need), and nothing uses it
 * before its size and CRC are right. After that nobody reads the card
 * for it: a card pulled out, slow or dead changes nothing, no task waits,
 * and no slot is lost. No file, one that is not this dictionary, a card
 * that fails, or no room: no dictionary until the app is started again.
 *
 * js8_dict_read() is sbx_js8_read_fn (shackbox_js8.h): any task. */
#ifndef JS8_DICT_H
#define JS8_DICT_H

#include <stdint.h>

/* the one file taken: tools/js8jsc's, of JS8Core 3d9fc41 (its words'
 * digest 0x2c2236ac). tools/release.py has the same size and its SHA-256;
 * tests/test_js8_dict.c checks both against the file, JS8_JSC in its
 * environment */
#define JS8_DICT_BYTES 3748919u
#define JS8_DICT_CRC   0x3BEFC5E4u      /* CRC-32 of the whole file */
#define JS8_DICT_EDGES (4u * 1024u)     /* what its parts lose at the spans' ends (whole sectors, aligned) */
#define JS8_DICT_CHUNK (32u * 512u)     /* read a turn of the remote task */

enum js8_dict_state {
    JS8_DICT_WAIT,                      /* no memory lent yet, or the file not looked for */
    JS8_DICT_LOADING,
    JS8_DICT_OK,                        /* in RAM, checked: js8_dict_read() answers */
    JS8_DICT_NONE,                      /* no such file on the card, or no card */
    JS8_DICT_BAD,                       /* a file, but not this dictionary, or damaged */
    JS8_DICT_CARD,                      /* the card failed */
    JS8_DICT_ROOM,                      /* no room beside the receiver */
};

struct js8_dict_mem {                   /* RAM the app may have */
    uint8_t *at;
    uint32_t len;
};

/* The js8 task, once, before the receiver has its memory: the app's free
 * spans @m (@n, 8 at most), the receiver in m[big] from its start, @rx bytes
 * for its biggest need. The dictionary takes the other spans, then m[big]'s
 * end. How much of m[big] is the receiver's: @rx at least, or all of it when
 * there is no room for both (then no dictionary) */
uint32_t js8_dict_lend(const struct js8_dict_mem *m, int n, int big, uint32_t rx);
/* The remote task, each turn, the card open: the next part of the file;
 * nothing while @hold (a transmission waiting or on) */
void js8_dict_poll(int hold);
/* any task */
int js8_dict_state(void);               /* enum js8_dict_state */
int js8_dict_ready(void);               /* JS8_DICT_OK: once so, so until the app ends */
/* the state in words, for the screen and the console, into @out */
void js8_dict_text(char *out, int size);
/* @len bytes at @offset of the file into @buf: 0, or -1 (not ready, past its
 * end) and nothing written. @ctx not used */
int js8_dict_read(void *ctx, uint32_t offset, uint8_t *buf, uint32_t len);

#endif

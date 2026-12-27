/* A stand-in for a part of the library in the simulator, which links no
 * Rust library: the JS8 inbox (shackbox_js8.h: sbx_js8_inbox_*), always
 * empty. Its answers are the library's for that. The street maps' are
 * fake_aprs_map.c's. */
#include <stdint.h>
#include "shackbox_js8.h"

uint32_t sbx_js8_inbox_bytes(void) { return 16; }
int sbx_js8_inbox_init(void *mem, uint32_t len) { return !mem ? -1 : len < 16 ? -2 : 0; }
void sbx_js8_inbox_done(void *mem) { (void)mem; }
int sbx_js8_inbox_count(void *mem) { return mem ? 0 : -9; }
int sbx_js8_inbox_get(void *mem, int i, struct sbx_js8_note *out) { (void)i, (void)out; return mem ? -1 : -9; }
int sbx_js8_inbox_deliver(void *mem, int i, char *buf, uint32_t len) { (void)i, (void)buf, (void)len; return mem ? -1 : -9; }
void sbx_js8_inbox_mark(void *mem, int i) { (void)mem, (void)i; }
void sbx_js8_inbox_remove(void *mem, int i) { (void)mem, (void)i; }
void sbx_js8_inbox_clear(void *mem) { (void)mem; }
uint32_t sbx_js8_inbox_save_len(void *mem) { (void)mem; return 0; }
uint32_t sbx_js8_inbox_save(void *mem, uint8_t *buf, uint32_t len) { (void)mem, (void)buf, (void)len; return 0; }
int sbx_js8_inbox_load(void *mem, const uint8_t *buf, uint32_t len) { (void)mem, (void)buf, (void)len; return 0; }

/* nothing in the text is for the inbox */
int sbx_js8_inbox_handle(void *mem, const char *my_call, const char *text, uint32_t now_s, struct sbx_js8_action *out)
{
    (void)mem, (void)my_call, (void)text, (void)now_s, (void)out;
    return 0;
}

/* The host tests' stand-ins for the hardware (host.c): regs.h and board.h
 * take these when not built for ARM. Also the checks every test uses. */
#ifndef HOST_H
#define HOST_H

#include <stdint.h>

/* Registers: each address its own 32-bit cell, zero until written. A test
 * sets what a driver reads (a pin level) and reads what it wrote. */
volatile void *host_reg(uint32_t addr);
#define REG8(a)  (*(volatile uint8_t *)host_reg(a))
#define REG16(a) (*(volatile uint16_t *)host_reg(a))
#define REG32(a) (*(volatile uint32_t *)host_reg(a))

/* The clock: each ticks() moves it on 10 us, so a driver's wait loops end;
 * delay_ms() moves it at once. */
extern uint32_t host_ticks;
static inline void ticks_start(void) {}
static inline uint32_t ticks(void) { return host_ticks += 60; }
static inline void delay_ms(uint32_t ms) { host_ticks += ms * 6000u; }

/* What say(), fail() and log_write() wrote, since host_text_clear() */
extern char host_text[4096];
void host_text_clear(void);
int host_text_has(const char *s);

/* The SD card: sd_read/sd_write on @size bytes at @image */
void host_card(uint8_t *image, uint32_t size);
/* A card write error, once: the next write after one to a sector in
 * [@lo, @lo + @n) fails (after a directory entry is written: the file's
 * old clusters being freed, E_NOTFREED); host_card_failed() is 1 once it
 * has. @n 0, or host_card(): no error. */
void host_card_fail_after(uint32_t lo, uint32_t n);
/* A card write error, once: the @nth write (1: the next) that covers
 * @sector fails, nothing written. @nth 0: no error. */
void host_card_fail_write(uint32_t sector, uint32_t nth);
int host_card_failed(void);
/* @on: that write error comes after the sectors are written (a card that
 * says a write failed though it was done); host_card(): off */
void host_card_fail_written(int on);
/* A card read error, once: the @nth read (1: the next) that covers
 * @sector fails; host_card_read_failed() is 1 once it has. @nth 0, or
 * host_card(): no error. */
void host_card_fail_read(uint32_t sector, uint32_t nth);
int host_card_read_failed(void);
/* Every write fails (@on 1), nothing written: a write-protected, full or
 * dying card, as the simulator's "card writefail" asks (sim/sim_common.c).
 * host_card(): off. */
void host_card_all_write_fail(int on);
/* The power goes after @n more writes: the later ones reach nothing (and
 * fail). -1, or host_card(): never. host_card_writes(): the writes since
 * the last call of either */
void host_card_cut_after(long n);
/* write @n from now (0 the next) fails, that one only, whichever sector it
 * is; host_card_cut_after(), or host_card(): off. host_card_writes()
 * counts from here. */
void host_card_fail_one(long n);
long host_card_writes(void);
/* Every read fails (@on 1): a card pulled or gone bad mid-use, as the
 * simulator's "card readfail" asks. host_card(): off. */
void host_card_all_read_fail(int on);
/* after it: that read and the @n - 1 of @sector after it (1: it alone) */
void host_card_fail_reads(uint32_t n);
/* The EEPROM: eeprom_read from @image (EEPROM_SIZE bytes), 0: no answer */
void host_eeprom(const uint8_t *image);

/* checks: on failure the file, line and values; check_done() prints the
 * count and gives main's return value */
extern int host_checks, host_failed;
int host_same(const char *a, const char *b);
#define CHECK(c) do { \
        host_checks++; \
        if (!(c)) { host_failed++; host_say_failed(__FILE__, __LINE__, #c, 0); } \
    } while (0)
#define CHECK_EQ(a, b) do { \
        long long a_ = (long long)(a), b_ = (long long)(b); \
        host_checks++; \
        if (a_ != b_) { host_failed++; host_say_differ(__FILE__, __LINE__, #a, a_, b_); } \
    } while (0)
#define CHECK_STR(a, b) do { \
        const char *a_ = (a), *b_ = (b); \
        host_checks++; \
        if (!host_same(a_, b_)) { host_failed++; host_say_str(__FILE__, __LINE__, #a, a_, b_); } \
    } while (0)
void host_say_failed(const char *file, int line, const char *what, const char *got);
void host_say_str(const char *file, int line, const char *what, const char *got,
                  const char *want);
void host_say_differ(const char *file, int line, const char *what, long long got, long long want);
int check_done(const char *name);

#endif

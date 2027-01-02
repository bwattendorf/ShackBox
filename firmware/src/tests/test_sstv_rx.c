/* sstv_rx.c's task and picture: made when the page opens, both gone when
 * it closes (the picture once a save asked is done), the heap as it was
 * before but for the mutex made once; the audio feed let go. On a card:
 * saved to \IC-705\SSTV until \SHACKBOX\SSTV is there, then to it,
 * the numbers going on; both folders listed, a picture in either shown. */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/recfile.c"

/* the Martin receiver's area: refused at the test's asking (a NULL from the
 * heap, as when another task takes the room between heap_room() and the
 * allocation; or init refusing the area) */
#define MRX 14000u
static int fail_mrx, refuse_init;
static void *test_malloc(size_t n);
#define pvPortMalloc test_malloc
#include "../app/sstv_rx.c"
#undef pvPortMalloc

static void *test_malloc(size_t n)
{
    if (fail_mrx && n == MRX)
        return 0;
    return pvPortMalloc(n);
}

/* what sstv_rx.c takes from the rest of the program */
struct gps_state gps;
static int audio_users;

int kit_rx_audio(int rx, void (*take)(int16_t s))
{
    CHECK_EQ(rx, KIT_RX_MAIN);
    CHECK(!take || take == sstv_rx_sample);
    audio_users = take != 0;
    return 0;
}

static int mrx_inits, mrx_dones;
uint32_t sbx_sstv_rxw_size(uint32_t modes) { return MRX; }
int sbx_sstv_rxw_init(void *mem, uint32_t len, uint32_t modes)
{
    if (!mem)
        return -1;
    if (len < MRX || refuse_init)
        return -2;
    mrx_inits++;
    return 0;
}
void sbx_sstv_rxw_set(void *mem, void (*start)(int mode), void (*line)(int y, const uint8_t *rgb),
                      void (*end)(int lost)) {}
void sbx_sstv_rxw_reset(void *mem) {}
/* what the two decoders are made to say, and whether each was fed */
static uint32_t mrx_signal;
static int pd_busy, pd_flags, mrx_fed, pd_fed;
uint32_t sbx_sstv_rxw_signal(void *mem) { return mem ? mrx_signal : 0; }
void sbx_sstv_rxw_push(void *mem, const int16_t *x, uint32_t n) { mrx_fed++; }
void sbx_sstv_rxw_done(void *mem) { mrx_dones += mem != 0; }
uint32_t sbx_sstv_seconds(int mode) { return 114; }

/* sstv_pd.c's (tested in test_sstv_pd.c): only the memory counts here */
void sstv_pd_init(struct sstv_pd *d, const struct sstv_pd_cb *cb) {}
void sstv_pd_reset(struct sstv_pd *d) {}
int sstv_pd_busy(const struct sstv_pd *d) { return pd_busy; }
int sstv_pd_flags(const struct sstv_pd *d) { return pd_flags; }
void sstv_pd_push(struct sstv_pd *d, const int16_t *x, uint32_t n) { pd_fed++; }
const struct sstv_pd_mode *sstv_pd_mode(int vis) { return 0; }
int sstv_pd_rows(int vis) { return 0; }
int sstv_pd_tenths(int vis) { return 0; }

/* sstv_pic.c's (tested in test_sstv_pic.c; its <string.h> and lib.h do not
 * go together on the host) */
void sstv_rs_reset(struct sstv_rs *r) {}
int sstv_rs_put(struct sstv_rs *r, int16_t s, int16_t *out) { return 0; }
void sstv_line_565(const uint8_t *rgb, uint16_t *out, int n) {}
static int blanks;
void sstv_bmp_blank(uint8_t *file) { blanks++; }
void sstv_rd_init(struct sstv_rd *r) {}
int sstv_rd_feed(struct sstv_rd *r, const uint8_t *p, uint32_t n, uint8_t *file) { return SSTV_RD_BAD; }
void sstv_name(char *out, int n) { format(out, 13, "SSTV%04d.BMP", n); }
int sstv_number(const char *name)       /* SSTV0001.BMP: 1; else -1 */
{
    int n = 0;

    if (strncmp(name, "SSTV", 4) || strcmp(name + 8, ".BMP"))
        return -1;
    for (int i = 4; i < 8; i++) {
        if (name[i] < '0' || name[i] > '9')
            return -1;
        n = n * 10 + name[i] - '0';
    }
    return n;
}
int sstv_db10(uint32_t ms) { return 0; }

#define LOCK sizeof(struct host_sem)    /* the mutex: made at the first open, kept */
#define PIC  ((size_t)SSTV_BMP_BYTES)
#define PD   sizeof(struct sstv_pd)     /* the PD receiver, taken and given back with the picture */

/* opened and closed: the task, the picture and the PD receiver gone each time */
static void test_cycles(void)
{
    size_t used = host_heap_used;
    int blocks = host_heap_blocks;

    for (int i = 0; i < 3; i++) {
        sstv_rx_on(1);
        CHECK_EQ(host_tasks_run(3), 1);
        CHECK_EQ(host_heap_used, used + LOCK + PIC + PD + MRX + STACK * sizeof(StackType_t) + sizeof(struct host_task));
        CHECK(pd != 0);
        CHECK(mrx != 0);
        CHECK(sstv_rx_pixels() != 0);
        CHECK_EQ(audio_users, 1);
        sstv_rx_on(0);
        CHECK_EQ(host_tasks_run(3), 0);
        CHECK_EQ(host_heap_used, used + LOCK);
        CHECK_EQ(host_heap_blocks, blocks + 1);
        CHECK_EQ(audio_users, 0);
        CHECK(!pic);
        CHECK(!pd);
        CHECK(!mrx);
        CHECK_EQ(mrx_dones, mrx_inits);
        CHECK_EQ(task, 0);
    }
    CHECK_EQ(host_heap_full, 0);
}

/* closed with a save asked: the picture and the task wait for the card */
static void test_save(void)
{
    size_t used = host_heap_used;

    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(2), 1);
    sstv_rx_ask(SSTV_J_SAVE, 0);
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(3), 1);
    CHECK(pic != 0);
    CHECK_EQ(audio_users, 0);
    sstv_rx_poll();                     /* the card's job (no card here: said so) */
    CHECK_EQ(host_tasks_run(2), 0);
    CHECK(!pic);
    CHECK_EQ(host_heap_used, used);
}

/* closed and opened again before the task saw it: the same task goes on;
 * closed before it ever ran: it ends at once */
static void test_quick(void)
{
    size_t used = host_heap_used;
    int made;

    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(2), 1);
    made = host_tasks_made;
    sstv_rx_on(0);
    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(2), 1);
    CHECK_EQ(host_tasks_made, made);
    CHECK_EQ(audio_users, 1);
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(2), 0);
    sstv_rx_on(1);
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(2), 0);
    CHECK_EQ(host_heap_used, used);
    CHECK_EQ(audio_users, 0);
}

/* the heap filled until @left bytes are free: the block that does it */
static void *fill_to(size_t left)
{
    return pvPortMalloc(xPortGetFreeHeapSize() - left);
}

/* not the room for the task and its picture: refused and said so (no_mem),
 * nothing taken; the task made but then not the room for the picture: the
 * same, the malloc-failed hook never reached; with the room: both */
static void test_no_room(void)
{
    struct sstv_status s;
    size_t used = host_heap_used;
    int made = host_tasks_made;
    void *f = fill_to(HEAP_TASK(STACK) + PIC + PD + MRX + HEAP_MARGIN - 1);

    sstv_rx_on(1);
    CHECK_EQ(host_tasks_made, made);
    sstv_rx_status(&s);
    CHECK(s.no_mem);
    CHECK_EQ(host_tasks_run(2), 0);
    sstv_rx_on(0);
    vPortFree(f);
    sstv_rx_on(1);                      /* the task made; then the heap taken */
    CHECK_EQ(host_tasks_made, made + 1);
    f = fill_to(PIC + PD + MRX + HEAP_MARGIN - 1);   /* the picture's and PD's room, not Martin's too */
    CHECK_EQ(host_tasks_run(2), 1);
    sstv_rx_status(&s);
    CHECK(s.no_mem);
    CHECK(!pic);
    CHECK(!pd);
    CHECK(!mrx);
    CHECK(!sstv_rx_pixels());
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(2), 0);
    vPortFree(f);
    CHECK_EQ(host_heap_full, 0);
    CHECK_EQ(host_heap_used, used);
    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(2), 1);
    sstv_rx_status(&s);
    CHECK(!s.no_mem);
    CHECK(pic != 0);
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(2), 0);
    CHECK_EQ(host_heap_used, used);
}

/* heap_room() said yes but the Martin receiver's area came back NULL, or
 * its init refused it: the picture and the PD receiver are given back too,
 * nothing is fed to a NULL area, and the page says there is no room (the
 * on-screen HEAP_NO_ROOM); the next open with the room works */
static void test_mrx_refused(void)
{
    struct sstv_status s;
    size_t used = host_heap_used;
    int16_t x[4] = { 0 };

    for (int how = 0; how < 2; how++) {
        fail_mrx = how == 0;
        refuse_init = how == 1;
        sstv_rx_on(1);
        CHECK_EQ(host_tasks_run(2), 1);
        sstv_rx_status(&s);
        CHECK(s.no_mem);
        CHECK(!pic);
        CHECK(!pd);
        CHECK(!mrx);
        CHECK(!sstv_rx_pixels());
        push(x, 4);                     /* no memory: nothing fed */
        CHECK_EQ(host_heap_used, used + STACK * sizeof(StackType_t) + sizeof(struct host_task));
        sstv_rx_on(0);
        CHECK_EQ(host_tasks_run(2), 0);
        CHECK_EQ(host_heap_used, used);
    }
    fail_mrx = refuse_init = 0;
    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(2), 1);
    sstv_rx_status(&s);
    CHECK(!s.no_mem);
    CHECK(pic != 0);
    CHECK(mrx != 0);
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(2), 0);
    CHECK_EQ(host_heap_used, used);
    CHECK_EQ(host_heap_full, 0);
}

/* measured on the radio (2026-12-16): with the BBS and HOME opened once
 * (both go on running by design), 340592 bytes of the heap were in use;
 * SSTV still opens on top of that, its picture, the PD receiver and all */
#define BACKGROUND_USED 340592u

static void test_after_background(void)
{
    struct sstv_status s;
    size_t used = host_heap_used;
    void *f = pvPortMalloc(BACKGROUND_USED - used);

    CHECK(f != 0);
    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(2), 1);
    sstv_rx_status(&s);
    CHECK(!s.no_mem);
    CHECK(pic != 0);
    CHECK(pd != 0);
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(2), 0);
    vPortFree(f);
    CHECK_EQ(host_heap_full, 0);
    CHECK_EQ(host_heap_used, used);
}

static void make_card(void);

/* lent to SSTV send (sstv_tx.c): nothing written, CLEAR and VIEW wait,
 * the picture kept past the page's close until given back and 100 ms on;
 * none to lend with nothing in it, a picture coming in, or lent already */
static void test_lend(void)
{
    struct sstv_status s;
    size_t used = host_heap_used;
    const uint8_t *p;
    uint8_t rgb[SSTV_W * 3] = { 0 };
    int b;

    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(2), 1);
    CHECK(sstv_rx_lend() == 0);         /* nothing in it yet */
    taskENTER_CRITICAL();
    st.has = 1;
    st.state = SSTV_S_RX;               /* one coming in */
    taskEXIT_CRITICAL();
    CHECK(sstv_rx_lend() == 0);
    taskENTER_CRITICAL();
    st.state = SSTV_S_DONE;
    taskEXIT_CRITICAL();
    sstv_rx_ask(SSTV_J_VIEW, "SSTV0001.BMP");    /* the card about to read one in */
    CHECK(sstv_rx_lend() == 0);
    sstv_rx_poll();                     /* (no card: said so) */
    p = sstv_rx_lend();
    CHECK(p != 0 && p == sstv_rx_pixels());
    CHECK(sstv_rx_lend() == 0);         /* once */
    /* a line coming: not kept, counted */
    on_line(3, rgb);
    sstv_rx_status(&s);
    CHECK_EQ(s.missed, 1);
    /* CLEAR: waits */
    b = blanks;
    sstv_rx_clear();
    CHECK_EQ(host_tasks_run(3), 1);
    CHECK_EQ(blanks, b);
    /* VIEW: refused, said so */
    make_card();
    sstv_rx_ask(SSTV_J_VIEW, "SSTV0001.BMP");
    sstv_rx_poll();
    sstv_rx_status(&s);
    CHECK_STR(s.note, "Sending the picture: VIEW after it");
    /* the page closed while sending: the picture stays */
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(5), 1);
    CHECK(pic != 0);
    sstv_rx_unlend();
    CHECK_EQ(host_tasks_run(1), 1);     /* not at once: the voc task may finish a line */
    CHECK(pic != 0);
    CHECK_EQ(host_tasks_run(20), 0);    /* then it goes */
    CHECK(!pic);
    CHECK_EQ(host_heap_used, used);
    sstv_rx_unlend();                   /* again: nothing */
    /* lent, given back, and open: CLEAR done then */
    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(2), 1);
    taskENTER_CRITICAL();
    st.has = 1;
    st.state = SSTV_S_DONE;
    taskEXIT_CRITICAL();
    CHECK(sstv_rx_lend() != 0);
    b = blanks;
    sstv_rx_clear();
    CHECK_EQ(host_tasks_run(3), 1);
    CHECK_EQ(blanks, b);
    sstv_rx_unlend();
    CHECK_EQ(host_tasks_run(20), 1);
    CHECK(blanks > b);
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(20), 0);
    CHECK(!pic);
    ic705_dir = 0;
}

static uint8_t image[16 << 20];

/* a FAT16 card with \IC-705, as card_open leaves it */
static void make_card(void)
{
    FILE *fp;

    if (system("rm -f sstv.img; mkfs.vfat -C -F 16 sstv.img 16384 >/dev/null") || !(fp = fopen("sstv.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_mkdir(0, SDP_OLD_HOME, DATE, 0, &ic705_dir), 0);
}

/* @name in folder @a (in the root) and @b, 1 if there */
static int there(const char *a, const char *b, const char *name)
{
    uint32_t d, c, s;

    return !fat_find_in(0, a, 1, &d, &s) && !fat_find_in(d, b, 1, &d, &s) && !fat_find_in(d, name, 0, &c, &s);
}

static void save_one(void)
{
    taskENTER_CRITICAL();
    st.has = 1;                         /* a picture heard */
    st.saved = 0;
    taskEXIT_CRITICAL();
    sstv_rx_ask(SSTV_J_SAVE, 0);
    sstv_rx_poll();
}

static void test_folders(void)
{
    struct sstv_status s;
    struct sstv_file f;

    make_card();
    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(2), 1);
    /* no \SHACKBOX (an older card, or its folder not made): \IC-705\SSTV, made, as before */
    save_one();
    CHECK(there(SDP_OLD_HOME, SSTV_DIR, "SSTV0001.BMP"));
    /* the start makes \SHACKBOX\SSTV: the next one goes there, its number after the old */
    CHECK_EQ(sdp_start(), 0);
    save_one();
    sstv_rx_status(&s);
    CHECK_STR(s.note, "Saved SSTV0002.BMP");
    CHECK(there(SDP_NEW_HOME, SDP_D_SSTV, "SSTV0002.BMP"));
    CHECK(!there(SDP_OLD_HOME, SSTV_DIR, "SSTV0002.BMP"));
    CHECK(there(SDP_OLD_HOME, SSTV_DIR, "SSTV0001.BMP"));    /* the old one left where it is */
    /* both listed, the newest first */
    sstv_rx_ask(SSTV_J_LOOK, 0);
    sstv_rx_poll();
    sstv_rx_status(&s);
    CHECK_EQ(s.n, 2);
    CHECK_EQ(sstv_rx_list(0, &f), 0);
    CHECK_STR(f.name, "SSTV0002.BMP");
    CHECK_EQ(sstv_rx_list(1, &f), 0);
    CHECK_STR(f.name, "SSTV0001.BMP");
    /* the old one is found to show (the stub reader calls every file not a BMP) */
    sstv_rx_ask(SSTV_J_VIEW, "SSTV0001.BMP");
    sstv_rx_poll();
    sstv_rx_status(&s);
    CHECK_STR(s.note, "SSTV0001.BMP: not a BMP this can show");
    sstv_rx_ask(SSTV_J_VIEW, "SSTV0009.BMP");
    sstv_rx_poll();
    sstv_rx_status(&s);
    CHECK_STR(s.note, "SSTV0009.BMP not found");
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(3), 0);
    CHECK(!pic);
    ic705_dir = 0;
}

/* who hears the audio: both while no picture is coming, the one it is for
 * while its syncs come, both again while they are missing (a new picture of
 * the other's modes may begin in the fade); its signal told to the page,
 * and the last picture's kept after its end */
static void test_fed(void)
{
    struct sstv_status s;
    int16_t x[4] = { 0 };

    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(2), 1);
    mrx_fed = pd_fed = 0;
    push(x, 4);
    CHECK_EQ(mrx_fed, 1);
    CHECK_EQ(pd_fed, 1);
    on_pd_start(8);
    pd_busy = 1;
    push(x, 4);
    CHECK_EQ(mrx_fed, 1);
    CHECK_EQ(pd_fed, 2);
    pd_flags = SSTV_PD_GONE | SSTV_PD_MISSING;
    push(x, 4);
    CHECK_EQ(mrx_fed, 2);
    CHECK_EQ(pd_fed, 3);
    sstv_rx_status(&s);
    CHECK_EQ(s.signal, SSTV_PD_GONE);
    pd_flags = SSTV_PD_RESUMED;
    push(x, 4);
    CHECK_EQ(mrx_fed, 2);
    on_pd_end(0);
    pd_busy = 0;
    pd_flags = 0;
    push(x, 4);
    sstv_rx_status(&s);
    CHECK_EQ(s.state, SSTV_S_DONE);
    CHECK_EQ(s.signal, SSTV_PD_RESUMED);
    /* the same with a Martin picture */
    mrx_fed = pd_fed = 0;
    on_martin_start(1);
    sstv_rx_status(&s);
    CHECK_EQ(s.signal, 0);
    push(x, 4);
    CHECK_EQ(mrx_fed, 1);
    CHECK_EQ(pd_fed, 0);
    mrx_signal = SSTV_PD_MISSING;
    push(x, 4);
    CHECK_EQ(pd_fed, 1);
    mrx_signal = SSTV_PD_JOINED;
    push(x, 4);
    CHECK_EQ(pd_fed, 1);
    sstv_rx_status(&s);
    CHECK_EQ(s.signal, SSTV_PD_JOINED);
    mrx_signal = 0;
    on_martin_end(0);
    sstv_rx_on(0);
    sstv_rx_poll();                     /* (the save AUTO SAVE may have asked) */
    CHECK_EQ(host_tasks_run(3), 0);
}

static void lines(int from, int to)
{
    static uint8_t rgb[SSTV_W * 3];

    for (int y = from; y < to; y++)
        on_line(y, rgb);
}

/* AUTO SAVE: a picture with a fade in it is one file, at its end; lines of
 * noise alone make none; and a new picture that begins in the fade waits for
 * the old one to be saved, each its own file */
static void test_autosave(void)
{
    struct sstv_status s;
    int n0, b;

    make_card();
    CHECK_EQ(sdp_start(), 0);
    sstv_rx_on(1);
    CHECK_EQ(host_tasks_run(2), 1);
    sstv_rx_ask(SSTV_J_LOOK, 0);
    sstv_rx_poll();
    sstv_rx_status(&s);
    n0 = s.n;
    /* one picture, faded and back: one file */
    on_pd_start(8);
    lines(0, 100);
    st.signal = SSTV_PD_GONE;
    lines(100, 150);
    CHECK_EQ(asked & SSTV_J_SAVE, 0);   /* nothing saved in the fade */
    st.signal = SSTV_PD_RESUMED;
    lines(150, 240);
    on_pd_end(0);
    sstv_rx_poll();
    sstv_rx_poll();
    sstv_rx_status(&s);
    CHECK_EQ(s.n, n0 + 1);
    CHECK(s.saved);
    CHECK_EQ(s.heard, 190);
    /* ten lines, then noise: not worth a file */
    on_pd_start(8);
    lines(0, 10);
    st.signal = SSTV_PD_GONE;
    lines(10, 240);
    on_pd_end(1);
    sstv_rx_poll();
    sstv_rx_status(&s);
    CHECK_EQ(s.n, n0 + 1);
    CHECK_EQ(s.state, SSTV_S_LOST);
    /* half a picture, a fade, and a new one: of the same decoder (its end
     * told first), then of the other (not told): the old one saved before
     * the new one blanks it */
    for (int other = 0; other < 2; other++) {
        on_pd_start(8);
        CHECK_EQ(clear_pending, 0);
        lines(0, 120);
        st.signal = SSTV_PD_GONE;
        lines(120, 130);
        b = blanks;
        if (other) {
            on_martin_start(1);
        } else {
            on_pd_end(1);
            on_pd_start(95);
        }
        sstv_rx_status(&s);
        CHECK_EQ(s.state, SSTV_S_RX);
        CHECK_EQ(s.line, 0);
        lines(0, 2);                    /* the card has not come yet */
        CHECK_EQ(blanks, b);
        sstv_rx_poll();
        sstv_rx_status(&s);
        CHECK_EQ(s.n, n0 + 2 + 2 * other);
        CHECK_EQ(s.missed, 2);
        CHECK(!s.saved);                /* that file is the old picture's */
        CHECK_EQ(s.name[0], 0);
        lines(2, 60);
        CHECK_EQ(blanks, b + 1);
        sstv_rx_status(&s);
        CHECK_EQ(s.missed, 2);
        if (other)
            on_martin_end(0);
        else
            on_pd_end(0);
        sstv_rx_poll();
        sstv_rx_status(&s);
        CHECK_EQ(s.n, n0 + 3 + 2 * other);
        CHECK(s.saved);
    }
    sstv_rx_on(0);
    CHECK_EQ(host_tasks_run(3), 0);
    CHECK(!pic);
    ic705_dir = 0;
}

int main(void)
{
    test_cycles();
    test_save();
    test_quick();
    test_no_room();
    test_mrx_refused();
    test_after_background();
    test_folders();
    test_lend();
    test_fed();
    test_autosave();
    return check_done("sstv_rx");
}

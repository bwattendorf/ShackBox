/* Voice memories (vmem.c, vmem_card.c) on a FAT16 card image in RAM, the
 * library's record functions stood in for (its own tests are
 * shackbox-modes' crates/voicemem): the memory lent at open and given back
 * at close (also with a job on the card, and while recording or playing);
 * the slots read at open; a clip recorded from the receive audio, saved
 * once when it ends, to VMEMn.SBV where recordings go; the longest clip
 * ended by itself; played back in place of the receive audio and the
 * receive audio back after; playing refused while transmitting, in DV and
 * while instant replay plays; recording ended when the radio keys (and
 * nothing in these files keys: tools/test_tx_paths.py); delete; a damaged
 * file said; no card; no memory. SEND's part (VMW_SEND, vmem_send_pcm):
 * the clip read and checked before it is ready, nothing to the speaker,
 * raised to its level, stopped, refused when damaged, silent or
 * transmitting, and gone with the page. The microphone (VMW_REC_MIC):
 * the DSP's probe asked on and off, its 48 kHz samples recorded (the
 * receive audio's not), the clip marked as the microphone's with its CRC
 * made again (checked here by a CRC of the test's own), no probe samples
 * ended and said, refused in DV; SEND sends only such clips: received
 * audio refused (97.113). */
#include <stdio.h>
#include <stdlib.h>
#include "rtos.h"
#include "../app/replay_buf.c"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"
#include "../app/recfile.c"
#include "../app/page_mem.c"
#include "radio.h"
#include "gps.h"
#include "play_tx.h"
#include "log.h"
#include "shackbox_voicemem.h"

struct radio_state radio;
struct radio_tx_state radio_tx;
struct gps_state gps;

static int audio_users, dsp_replay, play_starts, ahead_ms, instant_replay;
static uint32_t heard48;
static int16_t loudest;

void log_write(enum log_level level, const char *tag, const char *fmt, ...)
{
    (void)level, (void)tag, (void)fmt;
}

void radio_audio_use(int who, int on)
{
    audio_users = on ? audio_users | who : audio_users & ~who;
}

void radio_replay_audio(int on)
{
    dsp_replay = on;
}

static int mic_stream, mic_streams, mic_feed = 1;      /* the DSP's probe: asked on; sends */

void radio_src_stream(int on)
{
    mic_stream = on;
    mic_streams++;
}

void play_audio_start(void)
{
    play_starts++;
}

int play_audio_put(const int16_t *s, int n)
{
    for (int i = 0; i < n; i++)
        if (s[i] > loudest)
            loudest = s[i];
    heard48 += (uint32_t)n;
    ahead_ms += n / 48;
    return n;
}

int play_ahead_ms(void)
{
    return ahead_ms;
}

int replay_playing(void)
{
    return instant_replay;
}

const char *memory_mode_name(int mode)
{
    return mode == RADIO_FM ? "FM" : "USB";
}

/* ---- the library's record functions, a stand-in: a byte for two
 * samples (their count, not their sound); the header as the real one lays
 * it out (magic, samples at 12, data bytes at 16, name at 24), its last
 * byte a check of the data's length */
static int rec_on, play_on, slot_used[SBX_VM_SLOTS];
static int16_t play_level = 1000;   /* the samples played back */
static uint32_t rec_samples, rec_max, play_left, play_total, play_bytes, play_data;
static char fake_name[13];

static void fput32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}

static uint32_t fget32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

int sbx_vm_rec_begin(const char *name, int mode, int rate, uint32_t max_samples)
{
    (void)mode;
    if (rate != 8000)
        return 0;
    memset(fake_name, 0, sizeof fake_name);
    for (int i = 0; name && name[i] && i < 12; i++)
        fake_name[i] = name[i];
    rec_on = 1;
    rec_samples = 0;
    rec_max = max_samples;
    return 1;
}

int sbx_vm_rec_push(const int16_t *pcm, int n, uint8_t *out, int cap, int *taken)
{
    int k = 0;

    (void)pcm;
    if (!rec_on)
        return -1;
    while (k < n / 2 && k < cap && rec_samples < rec_max) {
        out[k++] = 0x77;
        rec_samples += 2;
    }
    if (taken)
        *taken = k * 2;
    return k;
}

int sbx_vm_rec_full(void)
{
    return rec_on && rec_samples >= rec_max;
}

int sbx_vm_rec_finish(uint8_t *tail, uint8_t header[SBX_VM_HEADER])
{
    (void)tail;
    if (!rec_on)
        return -1;
    rec_on = 0;
    memset(header, 0, SBX_VM_HEADER);
    memcpy(header, "SBVM", 4);
    fput32(header + 12, rec_samples);
    fput32(header + 16, rec_samples / 2);
    memcpy(header + 24, fake_name, 12);
    header[39] = (uint8_t)(rec_samples / 2);
    return 0;
}

int sbx_vm_play_begin(const uint8_t header[SBX_VM_HEADER])
{
    if (memcmp(header, "SBVM", 4))
        return -1;
    play_on = 1;
    play_total = fget32(header + 12);
    play_left = play_total;
    play_bytes = fget32(header + 16);
    play_data = 0;
    return 0;
}

int sbx_vm_play_push(const uint8_t *data, int n, int *taken, int16_t *pcm, int cap)
{
    int k = 0, used = 0;

    (void)data;
    if (!play_on)
        return -1;
    while (used < n && k + 2 <= cap && play_left) {
        pcm[k++] = play_level;
        pcm[k++] = (int16_t)-play_level;
        used++;
        play_left -= 2;
    }
    play_data += (uint32_t)used;
    *taken = used;
    return k;
}

uint32_t sbx_vm_play_samples(void)
{
    return play_total;
}

int sbx_vm_play_rate(void)
{
    return 8000;
}

int sbx_vm_play_finish(void)
{
    int r = play_on && play_data == play_bytes ? 0 : -6;

    play_on = 0;
    return r;
}

int sbx_vm_slot_file(int slot, char name[13])
{
    if (slot < 0 || slot >= SBX_VM_SLOTS)
        return 0;
    snprintf(name, 13, "VMEM%d.SBV", slot + 1);
    return 1;
}

static uint32_t slot_ms[SBX_VM_SLOTS];

int sbx_vm_slot_set(int slot, const uint8_t header[SBX_VM_HEADER])
{
    slot_used[slot] = header && !memcmp(header, "SBVM", 4);
    slot_ms[slot] = slot_used[slot] ? fget32(header + 12) / 8 : 0;
    return slot_used[slot];
}

int sbx_vm_slot_first_free(void)
{
    for (int i = 0; i < SBX_VM_SLOTS; i++)
        if (!slot_used[i])
            return i;
    return -1;
}

uint32_t sbx_vm_slot_ms(int slot)
{
    return slot_ms[slot];
}

#include "../app/vmem.c"
#include "../app/vmem_card.c"

/* ------------------------------------------------------------ the card */

static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f vmem.img; mkfs.vfat -C -F 16 vmem.img 16384 >/dev/null") || !(fp = fopen("vmem.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_write(0, "IC-705", zeros, 512 * v.spc, 0x5B87, 0), 0);
    for (uint32_t i = 0; i < v.root_sectors * 512; i += 32) {
        uint8_t *e = image + v.root_lba * 512 + i;

        if (!memcmp(e, "IC-705     ", 11)) {
            e[11] = 0x10;
            e[28] = e[29] = e[30] = e[31] = 0;
        }
    }
    cache_valid = 0;
    CHECK_EQ(fat_find_in(0, "IC-705", 1, &cluster, &size), 0);
    ic705_dir = cluster;
}

/* the file's size in RECORD's folder, -1 none */
static int32_t file_size(const char *name)
{
    uint32_t dir, cl, size;

    if (sdp_find(SDP_RECORD, name, &dir, &cl, &size))
        return -1;
    return (int32_t)size;
}

/* @n polls of 10 ms: the radio task's 160 samples and its poll, the remote
 * task's poll, the DSP playing 10 ms */
static void polls(int n)
{
    for (int k = 0; k < n; k++) {
        for (int i = 0; i < 160; i++)
            vmem_sample((int16_t)(i & 1 ? 3000 : -3000));
        for (int i = 0; mic_stream && mic_feed && i < 480; i++)
            vmem_mic_sample((int16_t)(i & 1 ? 2000 : -2000));
        vmem_poll();
        vmem_card_poll();
        ahead_ms = ahead_ms > 10 ? ahead_ms - 10 : 0;
    }
}

static struct vmem_status st(void)
{
    struct vmem_status s;

    vmem_status(&s);
    return s;
}

static int has(const char *s, const char *part)
{
    for (; *s; s++) {
        int i = 0;

        while (part[i] && s[i] == part[i])
            i++;
        if (!part[i])
            return 1;
    }
    return !*part;
}

static void test_vmem(void)
{
    size_t used0 = host_heap_used;
    struct vmem_status s;

    radio.hz = 145500000;
    radio.mode = RADIO_FM;

    /* no card: the page still opens, says so */
    ic705_dir = 0;
    CHECK_EQ(vmem_open(), 0);
    CHECK_EQ(host_heap_used, used0 + sizeof(struct vmem_mem));
    CHECK_EQ(vmem_open(), -1);                  /* one at a time */
    polls(2);
    s = st();
    CHECK_EQ(s.state, VM_IDLE);
    CHECK(has(s.note, "No card"));
    vmem_close();
    polls(1);
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(st().state, VM_NONE);

    make_card();
    CHECK_EQ(vmem_open(), 0);
    polls(2);
    s = st();
    CHECK_EQ(s.state, VM_IDLE);
    for (int i = 0; i < SBX_VM_SLOTS; i++)
        CHECK_EQ(s.ms[i], 0);

    /* record 3 s into slot 2: nothing on the card until it ends */
    vmem_ask(VMW_REC, 2);
    polls(1);
    CHECK_EQ(st().state, VM_REC);
    CHECK(audio_users & RADIO_AUDIO_VMEM);
    polls(300);
    s = st();
    CHECK(s.rec_ms >= 2900 && s.rec_ms <= 3010);
    CHECK_EQ(file_size("VMEM3.SBV"), -1);
    vmem_ask(VMW_STOP, 2);
    polls(2);
    s = st();
    CHECK_EQ(s.state, VM_IDLE);
    CHECK(!(audio_users & RADIO_AUDIO_VMEM));
    CHECK(has(s.note, "Saved to 3"));
    CHECK(s.ms[2] >= 2900 && s.ms[2] <= 3010);
    CHECK(has(s.what[2], "145.500 FM"));
    CHECK(file_size("VMEM3.SBV") > SBX_VM_HEADER + 11000);

    /* play it: in place of the receive audio, then the receive audio back */
    heard48 = 0;
    vmem_ask(VMW_PLAY, 2);
    polls(2);
    s = st();
    CHECK_EQ(s.state, VM_PLAY);
    CHECK_EQ(dsp_replay, 1);
    CHECK_EQ(play_starts, 1);
    CHECK(s.play_total_ms >= 2900);
    polls(400);
    s = st();
    CHECK_EQ(s.state, VM_IDLE);
    CHECK_EQ(dsp_replay, 0);
    CHECK(has(s.note, "Played"));
    CHECK(!has(s.note, "damaged"));
    CHECK(heard48 >= 6u * s.ms[2] * 8);         /* all of it, at 48 kHz */
    CHECK(loudest > 500);

    /* stopped half way */
    vmem_ask(VMW_PLAY, 2);
    polls(100);
    vmem_ask(VMW_STOP, 2);
    polls(1);
    CHECK_EQ(st().state, VM_IDLE);
    CHECK_EQ(dsp_replay, 0);

    /* refused: transmitting, a DV mode, instant replay playing, an empty slot */
    radio_tx.on = 1;
    vmem_ask(VMW_PLAY, 2);
    polls(2);
    CHECK_EQ(st().state, VM_IDLE);
    CHECK(has(st().note, "transmitting"));
    vmem_ask(VMW_REC, 2);
    polls(2);
    CHECK_EQ(st().state, VM_IDLE);
    radio_tx.on = 0;
    radio.mode = RADIO_DV;
    vmem_ask(VMW_PLAY, 2);
    polls(2);
    CHECK(has(st().note, "DV"));
    radio.mode = RADIO_FDV;             /* #107: FreeDV shares the play ring */
    vmem_ask(VMW_PLAY, 2);
    polls(2);
    CHECK_EQ(st().state, VM_IDLE);
    CHECK(has(st().note, "DV"));
    radio.mode = RADIO_FM;
    instant_replay = 1;
    vmem_ask(VMW_PLAY, 2);
    polls(2);
    CHECK(has(st().note, "instant replay"));
    instant_replay = 0;
    vmem_ask(VMW_PLAY, 5);
    polls(2);
    CHECK(has(st().note, "empty"));
    CHECK_EQ(dsp_replay, 0);

    /* playing ends when the radio keys */
    vmem_ask(VMW_PLAY, 2);
    polls(10);
    CHECK_EQ(st().state, VM_PLAY);
    radio_tx.on = 1;
    polls(1);
    CHECK_EQ(st().state, VM_IDLE);
    CHECK_EQ(dsp_replay, 0);
    radio_tx.on = 0;

    /* recording ends (and is kept) when the radio keys */
    vmem_ask(VMW_REC, 0);
    polls(100);
    radio_tx.on = 1;
    polls(3);
    radio_tx.on = 0;
    s = st();
    CHECK_EQ(s.state, VM_IDLE);
    CHECK(s.ms[0] >= 900 && s.ms[0] <= 1020);

    /* the longest clip ends by itself */
    vmem_ask(VMW_REC, 1);
    polls(VMEM_SECONDS * 100 + 50);
    s = st();
    CHECK_EQ(s.state, VM_IDLE);
    CHECK(s.ms[1] >= VMEM_SECONDS * 1000 - 20 && s.ms[1] <= VMEM_SECONDS * 1000);
    CHECK(file_size("VMEM2.SBV") <= (int32_t)VMEM_CLIP);

    /* closed and opened again: the slots read back from the card */
    vmem_close();
    polls(1);
    CHECK_EQ(host_heap_used, used0);
    CHECK_EQ(vmem_open(), 0);
    polls(2);
    s = st();
    CHECK(s.ms[0] > 0 && s.ms[1] > 0 && s.ms[2] > 0);
    CHECK_EQ(s.ms[3], 0);
    CHECK(has(s.what[2], "145.500 FM"));

    /* delete */
    vmem_ask(VMW_DELETE, 0);
    polls(2);
    s = st();
    CHECK_EQ(s.ms[0], 0);
    CHECK_EQ(file_size("VMEM1.SBV"), -1);
    CHECK(has(s.note, "deleted"));

    /* a damaged file: a short one plays what is there and says so */
    {
        uint32_t dir, cl, size;
        static uint8_t buf[4096] __attribute__((aligned(4)));

        CHECK_EQ(sdp_find(SDP_RECORD, "VMEM3.SBV", &dir, &cl, &size), 0);
        CHECK_EQ(fat_load(cl, 4096, buf, sizeof buf), 0);
        CHECK_EQ(fat_done(fat_write(dir, "VMEM3.SBV", buf, 2000, 0x5B87, 0)), 0);
        vmem_ask(VMW_PLAY, 2);
        polls(300);
        CHECK(has(st().note, "damaged"));
        /* not a voice memory at all */
        memset(buf, 0, 64);
        CHECK_EQ(fat_done(fat_write(dir, "VMEM3.SBV", buf, 512, 0x5B87, 0)), 0);
        vmem_ask(VMW_PLAY, 2);
        polls(3);
        CHECK(has(st().note, "not a voice memory"));
        CHECK_EQ(dsp_replay, 0);
    }

    /* closed while recording: dropped, nothing written, the memory back */
    vmem_ask(VMW_REC, 4);
    polls(50);
    vmem_close();
    polls(1);
    CHECK_EQ(file_size("VMEM5.SBV"), -1);
    CHECK(!(audio_users & RADIO_AUDIO_VMEM));
    CHECK_EQ(host_heap_used, used0);

    /* closed with the card's job not done: given back after it */
    CHECK_EQ(vmem_open(), 0);
    vmem_poll();                        /* the scan asked, not yet done */
    vmem_close();
    vmem_poll();
    CHECK(vmem_m != 0);
    vmem_card_poll();
    vmem_poll();
    CHECK(vmem_m == 0);
    CHECK_EQ(host_heap_used, used0);

    /* closed while playing: stopped, the receive audio back */
    CHECK_EQ(vmem_open(), 0);
    polls(2);
    vmem_ask(VMW_PLAY, 1);
    polls(10);
    CHECK_EQ(dsp_replay, 1);
    vmem_close();
    polls(1);
    CHECK_EQ(dsp_replay, 0);
    CHECK_EQ(host_heap_used, used0);

    /* no heap: refused */
    host_heap_largest = 1024;
    CHECK_EQ(vmem_open(), -1);
    host_heap_largest = (size_t)-1;
    CHECK_EQ(host_heap_used, used0);
}

/* CRC-32 (zlib's), bit by bit: the test's own */
static uint32_t crc_bits(uint32_t c, const uint8_t *p, uint32_t n)
{
    c = ~c;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++)
            c = c & 1 ? c >> 1 ^ 0xEDB88320u : c >> 1;
    }
    return ~c;
}

/* @name's record from the card into @buf: its size, -1 none */
static int32_t read_clip(const char *name, uint8_t *buf, uint32_t cap)
{
    uint32_t dir, cl, size;

    if (sdp_find(SDP_RECORD, name, &dir, &cl, &size) || size > cap || fat_load(cl, size, buf, cap))
        return -1;
    return (int32_t)size;
}

/* the microphone (the DSP's probe) recorded and marked */
static void test_mic(void)
{
    size_t used0 = host_heap_used;
    static uint8_t buf[VMEM_CLIP + 512] __attribute__((aligned(4)));
    struct vmem_status s;
    int32_t n;
    uint32_t c;

    CHECK_EQ(crc_bits(0, (const uint8_t *)"123456789", 9), 0xCBF43926u);
    radio.hz = 145500000;
    radio.mode = RADIO_FM;
    CHECK_EQ(vmem_open(), 0);
    polls(2);

    /* 2 s of the microphone into slot 4 */
    mic_streams = 0;
    vmem_ask(VMW_REC_MIC, 3);
    polls(1);
    s = st();
    CHECK_EQ(s.state, VM_REC);
    CHECK_EQ(s.rec_mic, 1);
    CHECK_EQ(mic_stream, 1);            /* the probe asked on */
    CHECK(!(audio_users & RADIO_AUDIO_VMEM));   /* not the receive audio */
    CHECK(has(s.note, "microphone"));
    polls(200);
    CHECK(st().rec_ms >= 1900 && st().rec_ms <= 2010);
    vmem_ask(VMW_STOP, 3);
    polls(2);
    s = st();
    CHECK_EQ(mic_stream, 0);            /* and off */
    CHECK_EQ(mic_streams, 2);
    CHECK_EQ(s.state, VM_IDLE);
    CHECK_EQ(s.rec_mic, 0);
    CHECK(has(s.note, "Saved to 4"));
    CHECK(s.ms[3] >= 1900 && s.ms[3] <= 2010);
    CHECK_EQ(s.mic[3], 1);
    /* on the card: byte 7 the microphone's, the CRC over the header as
       stored and the data */
    n = read_clip("VMEM4.SBV", buf, sizeof buf);
    CHECK(n > SBX_VM_HEADER + 7000);
    CHECK_EQ(buf[VMEM_SRC_BYTE], VMEM_SRC_MIC);
    CHECK(vmem_clip_mic(buf));
    c = crc_bits(crc_bits(0, buf, 36), buf + SBX_VM_HEADER, (uint32_t)n - SBX_VM_HEADER);
    CHECK_EQ(fget32(buf + 36), c);

    /* the receive audio: byte 7 left 0, not the microphone's */
    vmem_ask(VMW_REC, 4);
    polls(100);
    vmem_ask(VMW_STOP, 4);
    polls(2);
    CHECK_EQ(mic_streams, 2);           /* the probe not asked */
    n = read_clip("VMEM5.SBV", buf, sizeof buf);
    CHECK(n > SBX_VM_HEADER);
    CHECK_EQ(buf[VMEM_SRC_BYTE], 0);
    CHECK(!vmem_clip_mic(buf));
    CHECK_EQ(st().mic[4], 0);
    CHECK_EQ(st().mic[3], 1);

    /* no probe samples: ended after VMEM_MIC_WAIT_MS, said, nothing kept */
    mic_feed = 0;
    vmem_ask(VMW_REC_MIC, 5);
    polls(VMEM_MIC_WAIT_MS / 10 + 3);
    s = st();
    CHECK_EQ(s.state, VM_IDLE);
    CHECK(has(s.note, "no microphone audio"));
    CHECK_EQ(mic_stream, 0);
    CHECK_EQ(file_size("VMEM6.SBV"), -1);
    mic_feed = 1;

    /* refused in DV (the microphone is DV's) and while transmitting */
    radio.mode = RADIO_DV;
    mic_streams = 0;
    vmem_ask(VMW_REC_MIC, 5);
    polls(2);
    CHECK_EQ(st().state, VM_IDLE);
    CHECK(has(st().note, "DV"));
    radio.mode = RADIO_FDV;             /* #107: FreeDV's microphone too */
    vmem_ask(VMW_REC_MIC, 5);
    polls(2);
    CHECK_EQ(st().state, VM_IDLE);
    CHECK(has(st().note, "DV"));
    CHECK_EQ(mic_streams, 0);
    radio.mode = RADIO_FM;
    radio_tx.on = 1;
    vmem_ask(VMW_REC_MIC, 5);
    polls(2);
    CHECK_EQ(st().state, VM_IDLE);
    radio_tx.on = 0;
    CHECK_EQ(mic_streams, 0);

    /* closed while recording the microphone: the probe off, nothing kept */
    vmem_ask(VMW_REC_MIC, 5);
    polls(50);
    CHECK_EQ(mic_stream, 1);
    vmem_close();
    polls(1);
    CHECK_EQ(mic_stream, 0);
    CHECK_EQ(file_size("VMEM6.SBV"), -1);
    CHECK_EQ(host_heap_used, used0);

    /* opened again: the marks read back from the card */
    CHECK_EQ(vmem_open(), 0);
    polls(2);
    CHECK_EQ(st().mic[3], 1);
    CHECK_EQ(st().mic[4], 0);
    /* the slots as they were, for test_send */
    vmem_ask(VMW_DELETE, 3);
    polls(2);
    vmem_ask(VMW_DELETE, 4);
    polls(2);
    CHECK_EQ(st().ms[3], 0);
    CHECK_EQ(st().ms[4], 0);
    CHECK_EQ(st().mic[3], 0);
    vmem_close();
    polls(1);
}

/* SEND's part: the clip read for SEND (VM_SEND), pulled by gen_tx's
 * audio (vmem_send_pcm) and nothing to the speaker */
static void test_send(void)
{
    size_t used0 = host_heap_used;
    struct vmem_status s;
    int16_t b[200];
    long got = 0, n;
    int peak = 0;

    radio.hz = 145500000;
    radio.mode = RADIO_FM;
    CHECK_EQ(vmem_open(), 0);
    polls(2);
    vmem_ask(VMW_REC_MIC, 6);           /* 2 s of the microphone into slot 7 */
    polls(200);
    vmem_ask(VMW_STOP, 6);
    polls(2);
    CHECK(st().ms[6] >= 1900);

    /* nothing out before it is ready */
    CHECK_EQ(vmem_send_pcm(b, 100), 0);
    heard48 = 0;
    dsp_replay = 0;
    vmem_ask(VMW_SEND, 6);
    polls(2);
    s = st();
    CHECK_EQ(s.state, VM_SEND);
    CHECK(has(s.note, "Sending 7"));
    CHECK(s.play_total_ms >= 1900);
    polls(20);                          /* the radio task's polls: nothing played, still ready */
    CHECK_EQ(st().state, VM_SEND);
    CHECK_EQ(heard48, 0);
    CHECK_EQ(dsp_replay, 0);
    /* the clip, raised: 1000 at its loudest is under VMEM_SEND_PEAK /
       VMEM_SEND_GAIN_MAX, so the gain is the most there is */
    while ((n = vmem_send_pcm(b, 200)) > 0) {
        for (int i = 0; i < n; i++)
            if (abs(b[i]) > peak)
                peak = abs(b[i]);
        got += n;
        if (n < 200)
            break;
    }
    CHECK_EQ(peak, 1000 * VMEM_SEND_GAIN_MAX);
    CHECK(got >= 1900L * 8 && got <= (long)st().play_total_ms * 8 + 8);
    CHECK_EQ(vmem_send_pcm(b, 200), 0);
    CHECK(st().play_ms + 20 >= st().play_total_ms);
    vmem_ask(VMW_STOP, 6);              /* vmem_send.c: over */
    polls(1);
    s = st();
    CHECK_EQ(s.state, VM_IDLE);
    CHECK(has(s.note, "Sent"));
    CHECK_EQ(vmem_send_pcm(b, 200), 0);

    /* a loud clip: its loudest raised (or lowered) to VMEM_SEND_PEAK */
    play_level = 13000;
    vmem_ask(VMW_SEND, 6);
    polls(2);
    CHECK_EQ(st().state, VM_SEND);
    n = vmem_send_pcm(b, 200);
    CHECK_EQ(n, 200);
    CHECK(abs(b[0]) <= VMEM_SEND_PEAK && abs(b[0]) >= VMEM_SEND_PEAK - 200);
    /* stopped half way */
    vmem_ask(VMW_STOP, 6);
    polls(1);
    CHECK(has(st().note, "Stopped"));
    CHECK_EQ(st().state, VM_IDLE);

    /* silent: refused before anything is ready */
    play_level = VMEM_SEND_QUIET;
    vmem_ask(VMW_SEND, 6);
    polls(2);
    CHECK_EQ(st().state, VM_IDLE);
    CHECK(has(st().note, "silent"));
    CHECK_EQ(vmem_send_pcm(b, 200), 0);
    play_level = 1000;

    /* refused while transmitting, in DV, empty */
    radio_tx.on = 1;
    vmem_ask(VMW_SEND, 6);
    polls(2);
    CHECK_EQ(st().state, VM_IDLE);
    CHECK(has(st().note, "transmitting"));
    radio_tx.on = 0;
    radio.mode = RADIO_DMR;
    vmem_ask(VMW_SEND, 6);
    polls(2);
    CHECK(has(st().note, "DV"));
    radio.mode = RADIO_FDV;             /* #107 */
    vmem_ask(VMW_SEND, 6);
    polls(2);
    CHECK_EQ(st().state, VM_IDLE);
    CHECK(has(st().note, "DV"));
    radio.mode = RADIO_FM;
    vmem_ask(VMW_SEND, 3);
    polls(2);
    CHECK(has(st().note, "empty"));
    CHECK_EQ(st().state, VM_IDLE);

    /* damaged (cut short): its check fails, nothing ready */
    {
        uint32_t dir, cl, size;
        static uint8_t buf[4096] __attribute__((aligned(4)));

        CHECK_EQ(sdp_find(SDP_RECORD, "VMEM7.SBV", &dir, &cl, &size), 0);
        CHECK_EQ(fat_load(cl, 4096, buf, sizeof buf), 0);
        CHECK_EQ(fat_done(fat_write(dir, "VMEM7.SBV", buf, 2000, 0x5B87, 0)), 0);
        vmem_ask(VMW_SEND, 6);
        polls(3);
        CHECK_EQ(st().state, VM_IDLE);
        CHECK(has(st().note, "damaged"));
        CHECK_EQ(vmem_send_pcm(b, 200), 0);
    }

    /* received audio: refused once read (97.113), nothing ready */
    vmem_ask(VMW_REC, 5);
    polls(100);
    vmem_ask(VMW_STOP, 5);
    polls(2);
    CHECK(st().ms[5] > 0);
    CHECK_EQ(st().mic[5], 0);
    vmem_ask(VMW_SEND, 5);
    polls(3);
    CHECK_EQ(st().state, VM_IDLE);
    CHECK(has(st().note, "received audio"));
    CHECK_EQ(vmem_send_pcm(b, 200), 0);

    /* the page closed while it is ready: idle, the memory back, nothing out */
    vmem_ask(VMW_REC_MIC, 6);
    polls(100);
    vmem_ask(VMW_STOP, 6);
    polls(2);
    vmem_ask(VMW_SEND, 6);
    polls(2);
    CHECK_EQ(st().state, VM_SEND);
    vmem_close();
    polls(1);
    CHECK(vmem_m == 0);
    CHECK_EQ(vmem_send_pcm(b, 200), 0);
    CHECK_EQ(host_heap_used, used0);

    /* closed while it was being read: opened again, PLAY plays (not SEND) */
    CHECK_EQ(vmem_open(), 0);
    polls(2);
    vmem_ask(VMW_SEND, 6);
    vmem_poll();                        /* the read asked, not yet done */
    vmem_close();
    vmem_poll();
    vmem_card_poll();
    vmem_poll();
    CHECK(vmem_m == 0);
    CHECK_EQ(vmem_open(), 0);
    polls(2);
    vmem_ask(VMW_PLAY, 6);
    polls(3);
    CHECK_EQ(st().state, VM_PLAY);
    CHECK_EQ(dsp_replay, 1);
    vmem_close();
    polls(1);
    CHECK_EQ(host_heap_used, used0);
}

int main(void)
{
    test_vmem();
    test_mic();
    test_send();
    return check_done("test_vmem");
}

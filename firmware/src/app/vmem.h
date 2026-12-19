/* Voice memories (vmem.c, vmem_card.c, docs/VMEM.md): up to 8 short clips
 * of the receive audio, recorded to the card (VMEM1.SBV .. VMEM8.SBV where
 * recordings go, sd_paths.h SDP_RECORD) and played again through the
 * speaker. The record format and the IMA ADPCM coding are the library's
 * (shackbox_voicemem.h: 8 kHz, 4000 bytes a second, a CRC).
 *
 * REC MIC records the radio's microphone instead (radio_src_stream: the
 * DSP's probe, 48 kHz to 8 kHz here), and marks the clip as the
 * microphone's (VMEM_SRC_MIC). Only such clips are sent: received audio
 * is never put on the air again (47 CFR 97.113).
 *
 * Nothing here keys the transmitter. SEND (vmem_send.h) asks for a clip
 * with VMW_SEND: it is read, its check proved and its peak found before
 * anything is keyed (VM_SEND), and gen_tx then pulls it by
 * vmem_send_pcm() as the transmit audio; that needs the ARM's transmit
 * audio, off at compile time (TX_AUDIO_ARM_ENABLED 0) until its bench
 * checks pass, and SEND's own bench lock (docs/VMEM.md).
 *
 * Who does what:
 *   - the GUI task (the page) lends the memory when the page opens
 *     (vmem_open, page_mem_take: about 81 KB, a clip's room) and asks
 *     (vmem_ask); vmem_close asks for it back;
 *   - the radio task (main.c dsp_task) records (vmem_sample, the 16 kHz
 *     receive audio, to 8 kHz by instant replay's filter, replay_dec_put), plays (vmem_poll every
 *     10 ms: 8 kHz up to 48 kHz, replay_up6, play_audio_put, in place of
 *     the receive audio as instant replay does: radio_replay_audio) and is
 *     the only task that calls the library; it gives the memory back;
 *   - the remote task (vmem_card_poll) reads and writes the files.
 * A clip is held whole in the memory while it is recorded or played; the
 * card is written once a clip, when it ends. */
#ifndef VMEM_H
#define VMEM_H

#include <stdint.h>
#include "replay_buf.h"
#include "shackbox_voicemem.h"

#define VMEM_RATE     8000
#define VMEM_SECONDS  20                /* the longest clip */
#define VMEM_CHUNK    80                /* 10 ms at 8 kHz */
#define VMEM_DATA     (VMEM_SECONDS * VMEM_RATE / 2 + 1)        /* ADPCM bytes, the last half byte too */
/* the clip's room: the header and the data, in whole sectors (fat_load) */
#define VMEM_CLIP     ((SBX_VM_HEADER + VMEM_DATA + 511) / 512 * 512)

/* what the page asks (vmem_ask) */
enum { VMW_NONE, VMW_REC, VMW_STOP, VMW_PLAY, VMW_DELETE, VMW_SEND, VMW_REC_MIC };

/* Where a clip came from: the header's byte 7 (reserved, 0, in the
 * library's layout; covered by the record's CRC as stored, which is
 * rewritten when it is set). VMEM_SRC_MIC: recorded from the radio's
 * microphone (VMW_REC_MIC), the only clips SEND puts on the air; anything
 * else (0: the receive audio, and every clip made before) is received
 * audio, played back only (47 CFR 97.113: not retransmitted). */
#define VMEM_SRC_BYTE 7
#define VMEM_SRC_MIC  'M'
/* no probe sample this long after REC MIC: the DSP is not sending them */
#define VMEM_MIC_WAIT_MS 1000

/* where it is */
enum {
    VM_NONE,                            /* no memory: the page closed, or refused */
    VM_START,                           /* the slots being read */
    VM_IDLE,
    VM_REC,
    VM_SAVING,
    VM_LOADING,
    VM_PLAY,
    VM_SEND,                            /* read and checked, for SEND (vmem_send.h): vmem_send_pcm */
};

struct vmem_status {
    int state;                          /* VM_* */
    int slot;                           /* recorded, saved, loaded or played */
    uint32_t ms[SBX_VM_SLOTS];          /* each slot's length; 0 free */
    char what[SBX_VM_SLOTS][13];        /* each slot's name (the frequency and mode recorded) */
    uint8_t mic[SBX_VM_SLOTS];          /* 1: recorded from the microphone (SEND may send it) */
    int rec_mic;                        /* VM_REC: from the microphone, not the receive audio */
    uint32_t rec_ms, play_ms, play_total_ms;
    char note[64];                      /* what the last action came to */
    unsigned note_seq;                  /* moves on with each note */
};

/* the GUI task. vmem_open: 0, or -1 no memory (the page says so) or the
 * last page's not yet given back. vmem_ask: @what (VMW_*) for slot @slot;
 * taken up at the radio task's next poll. vmem_close: recording or playing
 * stopped (a recording not saved), the memory given back by the radio
 * task once the card is done with it. */
int vmem_open(void);
void vmem_ask(int what, int slot);
void vmem_close(void);
void vmem_status(struct vmem_status *out);      /* any task */

/* the radio task */
void vmem_sample(int16_t s);            /* a 16 kHz sample of the receive audio */
void vmem_mic_sample(int16_t s);        /* a 48 kHz sample of the microphone (the DSP's probe) */
/* any task: the header @hdr's clip is from the microphone */
int vmem_clip_mic(const uint8_t *hdr);
/* the record @clip (@n bytes: header, data) marked as the microphone's,
 * its CRC made again over the header as stored and the data */
void vmem_mark_mic(uint8_t *clip, uint32_t n);
void vmem_poll(void);                   /* every 10 ms */
/* SEND's clip (VM_SEND): up to @n samples at 8 kHz into @out, raised to
 * VMEM_SEND_PEAK at its loudest (VMEM_SEND_GAIN_MAX times at most);
 * fewer than @n at its end, 0 when not in VM_SEND (gen_tx's audio, the
 * radio task) */
int vmem_send_pcm(int16_t *out, int n);
#define VMEM_SEND_PEAK     26000        /* the clip's loudest at about -2 dBFS (TX_AUDIO.md) */
#define VMEM_SEND_GAIN_MAX 8            /* a quiet clip raised 18 dB at most */
#define VMEM_SEND_QUIET    256          /* a clip no louder than this is not sent (silence) */

/* the remote task, between transfers (vmem_card.c) */
void vmem_card_poll(void);

/* ---- between vmem.c and vmem_card.c (and the tests) */
enum { CJ_NONE, CJ_SCAN, CJ_SAVE, CJ_LOAD, CJ_DELETE, CJ_DONE };

struct vmem_mem {
    uint8_t clip[VMEM_CLIP] __attribute__((aligned(4)));   /* header, then data */
    uint32_t clip_n;                    /* bytes in it */
    uint8_t hdr[SBX_VM_SLOTS][SBX_VM_HEADER];   /* each file's header, as read */
    uint8_t have[SBX_VM_SLOTS];         /* a file there, its header read */
    char names[SBX_VM_SLOTS][13];       /* VMEM1.SBV .. (sbx_vm_slot_file) */
    int16_t pcm[VMEM_CHUNK];
    int16_t s48[VMEM_CHUNK * REPLAY_UP];
    struct replay_dec dec;              /* 16 to 8 kHz (recording) */
    struct replay_up up;                /* 8 to 48 kHz (playing) */
    int npcm;                           /* in pcm[] (recording) */
    uint32_t pos;                       /* playing: the next data byte */
    int draining, drain_polls;
};

/* the card's job: set by the radio task (CJ_SCAN .. CJ_DELETE, with
 * vmem_card_slot), CJ_DONE and vmem_card_result (0 or an E_ code) by the
 * remote task */
extern struct vmem_mem *volatile vmem_m;
extern volatile int vmem_card_job, vmem_card_slot, vmem_card_result;

#endif

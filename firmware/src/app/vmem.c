/* Voice memories, the radio task's side and the page's asking: see vmem.h */
#include "FreeRTOS.h"
#include "task.h"
#include "lib.h"
#include "memory.h"
#include "page_mem.h"
#include "play_tx.h"
#include "radio.h"
#include "replay.h"
#include "vmem.h"

#define AHEAD_MS 40                     /* the sound kept this far ahead of the DSP (as replay.c) */
#define FEED_MAX 8
#define DRAIN_MS 200

struct vmem_mem *volatile vmem_m;
volatile int vmem_card_job, vmem_card_slot, vmem_card_result;

/* asked by the GUI task, taken by the radio task */
static volatile int want, want_slot, release;

/* the radio task's */
static int state;                       /* VM_*; VM_NONE without vmem_m */
static int slot;
static int posted;                      /* the card job asked (CJ_*) */
static int loading_send;                /* the clip read for SEND, not to play */
static int32_t send_gain;               /* SEND's gain, Q8 */
static int rec_mic;                     /* recording the microphone (the probe), not the receive audio */
static uint32_t mic_heard;              /* probe samples in this recording */
static int mic_acc, mic_k, rec_polls;

/* shared: under a critical section */
static struct vmem_status vs;

static void note(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

static void note(const char *fmt, ...)
{
    char t[sizeof vs.note];
    va_list ap;

    va_start(ap, fmt);
    vformat(t, sizeof t, fmt, ap);
    va_end(ap);
    taskENTER_CRITICAL();
    memcpy(vs.note, t, sizeof t);
    vs.note_seq++;
    taskEXIT_CRITICAL();
}

static void set_state(int s)
{
    state = s;
    taskENTER_CRITICAL();
    vs.state = s;
    vs.slot = slot;
    taskEXIT_CRITICAL();
}

/* ------------------------------------------------------------ the GUI task */

int vmem_open(void)
{
    struct vmem_mem *m;

    if (vmem_m)
        return -1;                      /* the last page's, not yet given back */
    if (!(m = page_mem_take(sizeof *m, "voice memories")))
        return -1;
    memset(m, 0, sizeof *m);
    want = VMW_NONE;
    release = 0;
    taskENTER_CRITICAL();
    memset(&vs, 0, sizeof vs);
    vs.state = VM_START;
    taskEXIT_CRITICAL();
    vmem_m = m;                         /* the radio task starts with it */
    return 0;
}

void vmem_ask(int what, int s)
{
    if (s < 0 || s >= SBX_VM_SLOTS)
        return;
    want_slot = s;
    want = what;
}

void vmem_close(void)
{
    release = 1;
}

void vmem_status(struct vmem_status *out)
{
    taskENTER_CRITICAL();
    *out = vs;
    taskEXIT_CRITICAL();
}

/* the card's job @job for the slot: to the remote task */
static void post(int job)
{
    posted = job;
    vmem_card_slot = slot;
    vmem_card_job = job;
}

/* ------------------------------------------------------------ recording */

int vmem_clip_mic(const uint8_t *hdr)
{
    return hdr && hdr[VMEM_SRC_BYTE] == VMEM_SRC_MIC;
}

void vmem_mark_mic(uint8_t *clip, uint32_t n)
{
    uint32_t c;

    if (n < SBX_VM_HEADER)
        return;
    clip[VMEM_SRC_BYTE] = VMEM_SRC_MIC;
    c = crc32_more(crc32(clip, 36), clip + SBX_VM_HEADER, n - SBX_VM_HEADER);
    for (int i = 0; i < 4; i++)
        clip[36 + i] = (uint8_t)(c >> (8 * i));
}

/* a 16 kHz sample into the recording: to 8 kHz, coded in chunks */
static void rec_put(struct vmem_mem *m, int16_t s)
{
    int16_t o;
    int taken, n;

    if (!replay_dec_put(&m->dec, s, &o))
        return;
    m->pcm[m->npcm++] = o;
    if (m->npcm < VMEM_CHUNK)
        return;
    m->npcm = 0;
    n = sbx_vm_rec_push(m->pcm, VMEM_CHUNK, m->clip + m->clip_n, (int)(VMEM_CLIP - m->clip_n - 1), &taken);
    if (n > 0)
        m->clip_n += (uint32_t)n;
}

void vmem_sample(int16_t s)
{
    struct vmem_mem *m = vmem_m;

    if (state == VM_REC && !rec_mic && m)
        rec_put(m, s);
}

/* the microphone at 48 kHz: three averaged to 16 kHz (nulls at 16 and 32
 * kHz), then as the receive audio (replay_dec_put's low-pass to 8 kHz) */
void vmem_mic_sample(int16_t s)
{
    struct vmem_mem *m = vmem_m;

    if (state != VM_REC || !rec_mic || !m)
        return;
    mic_heard++;
    mic_acc += s;
    if (++mic_k < 3)
        return;
    rec_put(m, (int16_t)(mic_acc / 3));
    mic_acc = mic_k = 0;
}

static void rec_begin(struct vmem_mem *m, int mic)
{
    char name[12];
    uint32_t hz = radio.hz;

    if (radio_tx.on) {
        note("Not while transmitting");
        return;
    }
    if (mic && (RADIO_MODE_DV(radio.mode) || RADIO_MODE_FDV(radio.mode))) {     /* FreeDV's too (#107) */
        note("Not in a DV mode (the microphone is DV's)");
        return;
    }
    if (replay_playing()) {
        note("Not while instant replay plays");
        return;
    }
    format(name, sizeof name, "%u.%03u %s", (unsigned)(hz / 1000000), (unsigned)(hz % 1000000 / 1000),
           memory_mode_name(radio.mode));
    if (!sbx_vm_rec_begin(name, radio.mode, VMEM_RATE, VMEM_SECONDS * VMEM_RATE)) {
        note("Could not start");
        return;
    }
    memset(&m->dec, 0, sizeof m->dec);
    m->npcm = 0;
    m->clip_n = SBX_VM_HEADER;          /* the header made last, over these */
    rec_mic = mic;
    mic_heard = 0;
    mic_acc = mic_k = rec_polls = 0;
    if (mic)
        radio_src_stream(1);            /* the DSP's probe: the microphone, 48 kHz */
    else
        radio_audio_use(RADIO_AUDIO_VMEM, 1);
    taskENTER_CRITICAL();
    vs.rec_ms = 0;
    vs.rec_mic = mic;
    taskEXIT_CRITICAL();
    set_state(VM_REC);
    if (mic)
        note("Recording the microphone to %d: speak; STOP ends it (%d s at most)", slot + 1, VMEM_SECONDS);
    else
        note("Recording to %d: STOP ends it (%d s at most)", slot + 1, VMEM_SECONDS);
}

/* the recording ended: saved (@keep), or dropped */
static void rec_end(struct vmem_mem *m, int keep)
{
    uint8_t header[SBX_VM_HEADER];
    int n;

    if (rec_mic)
        radio_src_stream(0);            /* the probe off: the slot's words back */
    else
        radio_audio_use(RADIO_AUDIO_VMEM, 0);
    n = sbx_vm_rec_finish(m->clip + m->clip_n, header);
    if (n > 0)
        m->clip_n += (uint32_t)n;
    memcpy(m->clip, header, SBX_VM_HEADER);
    if (rec_mic)
        vmem_mark_mic(m->clip, m->clip_n);      /* SEND may send it: the operator's own voice */
    rec_mic = 0;
    taskENTER_CRITICAL();
    vs.rec_mic = 0;
    taskEXIT_CRITICAL();
    if (!keep || m->clip_n <= SBX_VM_HEADER) {
        set_state(VM_IDLE);
        if (keep)
            note("Nothing recorded");
        return;
    }
    post(CJ_SAVE);
    set_state(VM_SAVING);
}

/* ------------------------------------------------------------ playing */

static void play_end(const char *why)
{
    radio_replay_audio(0);              /* the receive audio again, at once */
    set_state(VM_IDLE);
    taskENTER_CRITICAL();
    vs.play_ms = vs.play_total_ms = 0;
    taskEXIT_CRITICAL();
    if (why)
        note("%s", why);
}

/* why a clip may not play now, 0 if it may */
static const char *refusal(void)
{
    if (radio_tx.on)
        return "Not while transmitting";
    if (RADIO_MODE_DV(radio.mode) || RADIO_MODE_FDV(radio.mode))   /* FreeDV shares the play ring (#107) */
        return "Not in a DV mode";
    if (replay_playing())
        return "Not while instant replay plays";
    return 0;
}

static void play_begin(struct vmem_mem *m)
{
    const char *why = refusal();
    int r;

    if (why) {
        note("%s", why);
        set_state(VM_IDLE);
        return;
    }
    if ((r = sbx_vm_play_begin(m->clip))) {
        note("Memory %d is not a voice memory (%d)", slot + 1, r);
        set_state(VM_IDLE);
        return;
    }
    m->pos = SBX_VM_HEADER;
    m->draining = m->drain_polls = 0;
    memset(&m->up, 0, sizeof m->up);
    play_audio_start();                 /* the sound line, from silence */
    radio_replay_audio(1);              /* the DSP plays it in place of the receive audio */
    taskENTER_CRITICAL();
    vs.play_ms = 0;
    vs.play_total_ms = sbx_vm_play_samples() / (VMEM_RATE / 1000);
    taskEXIT_CRITICAL();
    set_state(VM_PLAY);
    note("Playing %d", slot + 1);
}

static void play_feed(struct vmem_mem *m)
{
    const char *why = refusal();

    if (why) {
        play_end(why);
        return;
    }
    if (m->draining) {                  /* sent: heard once the DSP has played it */
        if (play_ahead_ms() <= 0 || ++m->drain_polls * 10 >= DRAIN_MS)
            play_end(sbx_vm_play_finish() ? "Played; the memory is damaged (its check failed)" : "Played");
        return;
    }
    for (int k = 0; k < FEED_MAX && play_ahead_ms() < AHEAD_MS; k++) {
        int taken = 0, n = 0;

        if (m->pos < m->clip_n)
            n = sbx_vm_play_push(m->clip + m->pos, (int)(m->clip_n - m->pos), &taken, m->pcm, VMEM_CHUNK);
        if (n < 0)
            n = 0;
        m->pos += (uint32_t)(taken > 0 ? taken : 0);
        if (n < VMEM_CHUNK)
            memset(m->pcm + n, 0, (size_t)(VMEM_CHUNK - n) * sizeof m->pcm[0]);
        replay_up6(&m->up, m->pcm, VMEM_CHUNK, m->s48);
        if (play_audio_put(m->s48, VMEM_CHUNK * REPLAY_UP) <= 0) {
            play_end("No sound line to the DSP");
            return;
        }
        taskENTER_CRITICAL();
        vs.play_ms += (uint32_t)n / (VMEM_RATE / 1000);
        taskEXIT_CRITICAL();
        if (n < VMEM_CHUNK) {
            m->draining = 1;
            return;
        }
    }
}

/* ------------------------------------------------------------ SEND */

/* why a clip may not be readied for SEND now, 0 if it may */
static const char *send_refusal(void)
{
    if (radio_tx.on)
        return "Not while transmitting";
    if ((RADIO_MODE_DV(radio.mode) && radio.mode != RADIO_DV) || RADIO_MODE_FDV(radio.mode))
        return "Not in this DV mode: D-STAR only";      /* (D-STAR: dv_send.h) */
    if (replay_playing())
        return "Not while instant replay plays";
    return 0;
}

/* the clip read for SEND: decoded once to prove its check and find its
 * peak (nothing keyed yet), then ready from its start (VM_SEND) */
static void send_begin(struct vmem_mem *m)
{
    uint32_t pos = SBX_VM_HEADER;
    int peak = 0, n, taken;

    if (!vmem_clip_mic(m->clip)) {      /* 97.113: received audio is not sent again */
        note("Not sent: memory %d is received audio; only your MIC recordings go on the air", slot + 1);
        set_state(VM_IDLE);
        return;
    }
    if (sbx_vm_play_begin(m->clip)) {
        note("Memory %d is not a voice memory", slot + 1);
        set_state(VM_IDLE);
        return;
    }
    do {
        taken = 0;
        n = sbx_vm_play_push(m->clip + pos, (int)(m->clip_n - pos), &taken, m->pcm, VMEM_CHUNK);
        pos += (uint32_t)(taken > 0 ? taken : 0);
        for (int i = 0; i < n; i++) {
            int a = m->pcm[i] < 0 ? -m->pcm[i] : m->pcm[i];

            if (a > peak)
                peak = a;
        }
    } while (n > 0 && pos <= m->clip_n);
    if (sbx_vm_play_finish()) {
        note("Not sent: memory %d is damaged (its check failed)", slot + 1);
        set_state(VM_IDLE);
        return;
    }
    if (peak <= VMEM_SEND_QUIET) {
        note("Not sent: memory %d is silent", slot + 1);
        set_state(VM_IDLE);
        return;
    }
    send_gain = (int32_t)VMEM_SEND_PEAK * 256 / peak;
    if (send_gain > VMEM_SEND_GAIN_MAX * 256)
        send_gain = VMEM_SEND_GAIN_MAX * 256;
    sbx_vm_play_begin(m->clip);         /* from the start again */
    m->pos = SBX_VM_HEADER;
    taskENTER_CRITICAL();
    vs.play_ms = 0;
    vs.play_total_ms = sbx_vm_play_samples() / (VMEM_RATE / 1000);
    taskEXIT_CRITICAL();
    set_state(VM_SEND);
    note("Sending %d", slot + 1);
}

static void send_end(const char *why)
{
    set_state(VM_IDLE);
    taskENTER_CRITICAL();
    vs.play_ms = vs.play_total_ms = 0;
    taskEXIT_CRITICAL();
    if (why)
        note("%s", why);
}

int vmem_send_pcm(int16_t *out, int n)
{
    struct vmem_mem *m = vmem_m;
    int done = 0;

    if (!m || state != VM_SEND || n <= 0)
        return 0;
    while (done < n && m->pos < m->clip_n) {
        int taken = 0, want = n - done > VMEM_CHUNK ? VMEM_CHUNK : n - done,
            k = sbx_vm_play_push(m->clip + m->pos, (int)(m->clip_n - m->pos), &taken, out + done, want);

        if (k <= 0)
            break;
        m->pos += (uint32_t)(taken > 0 ? taken : 0);
        for (int i = done; i < done + k; i++) {
            int32_t v = ((int32_t)out[i] * send_gain) >> 8;

            out[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
        done += k;
    }
    taskENTER_CRITICAL();
    vs.play_ms += (uint32_t)done / (VMEM_RATE / 1000);
    taskEXIT_CRITICAL();
    return done;
}

/* ------------------------------------------------------------ the poll */

static void publish_slots(struct vmem_mem *m)
{
    taskENTER_CRITICAL();
    for (int i = 0; i < SBX_VM_SLOTS; i++) {
        vs.ms[i] = sbx_vm_slot_ms(i);
        vs.mic[i] = m->have[i] && vmem_clip_mic(m->hdr[i]);
        memset(vs.what[i], 0, sizeof vs.what[i]);
        if (m->have[i])
            memcpy(vs.what[i], m->hdr[i] + 24, 12);    /* the header's name, bytes 24..35 */
    }
    taskEXIT_CRITICAL();
}

/* the card's job done */
static void card_done(struct vmem_mem *m, int job)
{
    int r = vmem_card_result, s = vmem_card_slot;

    if (job == CJ_SCAN) {
        for (int i = 0; i < SBX_VM_SLOTS; i++)
            sbx_vm_slot_set(i, m->have[i] ? m->hdr[i] : 0);
        publish_slots(m);
        set_state(VM_IDLE);
        if (r)
            note("No card");
    } else if (job == CJ_SAVE) {
        if (!r) {
            sbx_vm_slot_set(s, m->clip);
            note("Saved to %d (%u s)", s + 1, (unsigned)((sbx_vm_slot_ms(s) + 500) / 1000));
        } else {
            note("Not saved: the card said no (%d)", r);
        }
        publish_slots(m);
        set_state(VM_IDLE);
    } else if (job == CJ_LOAD) {
        int for_send = loading_send;

        loading_send = 0;
        if (r) {
            note("Memory %d could not be read (%d)", s + 1, r);
            set_state(VM_IDLE);
        } else if (for_send) {
            send_begin(m);
        } else {
            play_begin(m);
        }
    } else if (job == CJ_DELETE) {
        if (!r)
            sbx_vm_slot_set(s, 0);
        publish_slots(m);
        set_state(VM_IDLE);
        if (r)
            note("Not deleted (%d)", r);
        else
            note("Memory %d deleted", s + 1);
    }
}

void vmem_poll(void)
{
    struct vmem_mem *m = vmem_m;
    int w;

    if (!m)
        return;
    if (state == VM_NONE) {             /* a page opened: the slots' names, then their files */
        for (int i = 0; i < SBX_VM_SLOTS; i++)
            sbx_vm_slot_file(i, m->names[i]);
        post(CJ_SCAN);
        set_state(VM_START);
    }
    if (release) {                      /* the page closed */
        if (state == VM_REC)
            rec_end(m, 0);
        if (state == VM_PLAY)
            play_end(0);
        if (state == VM_SEND)
            send_end(0);
        if (vmem_card_job != CJ_NONE && vmem_card_job != CJ_DONE)
            return;                     /* the card's job first */
        vmem_card_job = CJ_NONE;
        vmem_m = 0;
        state = VM_NONE;
        loading_send = 0;
        release = 0;
        vPortFree(m);
        taskENTER_CRITICAL();
        vs.state = VM_NONE;
        taskEXIT_CRITICAL();
        return;
    }
    if (vmem_card_job == CJ_DONE) {
        vmem_card_job = CJ_NONE;
        card_done(m, posted);
    }
    w = want;
    want = VMW_NONE;
    if (w == VMW_STOP) {
        if (state == VM_REC)
            rec_end(m, 1);
        else if (state == VM_PLAY)
            play_end("Stopped");
        else if (state == VM_SEND)
            send_end(vs.play_ms + 50 >= vs.play_total_ms ? "Sent" : "Stopped");
    } else if (w != VMW_NONE && state == VM_IDLE && vmem_card_job == CJ_NONE) {
        slot = want_slot;
        if (w == VMW_REC || w == VMW_REC_MIC) {
            rec_begin(m, w == VMW_REC_MIC);
        } else if (w == VMW_PLAY) {
            const char *why = refusal();

            if (why) {
                note("%s", why);
            } else if (!sbx_vm_slot_ms(slot) && !m->have[slot]) {
                note("Memory %d is empty", slot + 1);
            } else {
                post(CJ_LOAD);
                set_state(VM_LOADING);
            }
        } else if (w == VMW_SEND) {
            const char *why = send_refusal();

            if (why) {
                note("%s", why);
            } else if (!sbx_vm_slot_ms(slot) && !m->have[slot]) {
                note("Memory %d is empty", slot + 1);
            } else {
                loading_send = 1;
                post(CJ_LOAD);
                set_state(VM_LOADING);
            }
        } else if (w == VMW_DELETE && m->have[slot]) {
            post(CJ_DELETE);
            set_state(VM_SAVING);       /* (the card busy) */
        }
    }
    if (state == VM_REC) {
        uint32_t ms = (m->clip_n - SBX_VM_HEADER) * 2 / (VMEM_RATE / 1000);

        taskENTER_CRITICAL();
        vs.rec_ms = ms;
        taskEXIT_CRITICAL();
        if (rec_mic && !mic_heard && ++rec_polls * 10 >= VMEM_MIC_WAIT_MS) {
            rec_end(m, 0);
            note("Not recorded: no microphone audio from the DSP");
        } else if (radio_tx.on)
            rec_end(m, 1);              /* keyed: what came before is kept */
        else if (sbx_vm_rec_full() || m->clip_n + VMEM_CHUNK / 2 + 2 >= VMEM_CLIP)
            rec_end(m, 1);
    } else if (state == VM_PLAY) {
        play_feed(m);
    }
}

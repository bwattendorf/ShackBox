/* The microphone, PTT and loudspeaker for one voice network: net_audio.h.
 * Nothing here keys the transmitter. */
#include "FreeRTOS.h"
#include "task.h"
#include "heap_room.h"
#include "lib.h"
#include "net_audio.h"
#include "nt_mic.h"
#include "radio.h"

#define MIC_N   2048                    /* 256 ms */
#define PCM_N   4096                    /* 512 ms */
#define PCM_OLD_MS 200                  /* less than a gathering and no more coming: played as it is */
#define AHEAD_MS 60                     /* the speaker's ring filled this far */

struct na {
    struct nt_dec dec;                  /* the radio task's */
    int16_t mic[MIC_N];                 /* radio task -> the owner's */
    volatile uint32_t mic_wr, mic_rd;
    int16_t pcm[PCM_N];                 /* the owner's -> voc task */
    volatile uint32_t pcm_wr, pcm_rd;
    volatile uint32_t pcm_ms;           /* when the last came */
};
static struct na *volatile A;
static volatile uint8_t owner, ptt, talk;
static volatile uint32_t lost, gather;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* ------------------------------------------------------------ the radio task */

static void na_ptt_edge(int edge)
{
    ptt = edge == 1;
    if (!edge)
        talk = 0;                       /* let go: nothing more is taken, at once */
}

static void (*volatile poll_before)(void);

static void na_radio_poll(void)
{
    static uint8_t probe;

    if (poll_before)
        poll_before();                  /* Network Terminal's: a talk of its own to end */
    if (talk == probe)
        return;
    probe = talk;
    if (probe && A)
        nt_dec_init(&A->dec);
    radio_src_stream(probe);            /* the microphone at 48 kHz; nothing keyed */
}

void na_mic_sample(int16_t s)
{
    struct na *a = A;
    int16_t o;

    if (!talk || !a || !nt_dec_put(&a->dec, s, &o))
        return;
    if (a->mic_wr - a->mic_rd >= MIC_N) {
        lost++;
        return;
    }
    a->mic[a->mic_wr % MIC_N] = o;
    __asm__ volatile("" ::: "memory");  /* the sample before the index */
    a->mic_wr++;
}

/* ------------------------------------------------------------ the voc task */

int na_voc_pull(int16_t *out, int ahead_ms)
{
    static uint8_t going;
    struct na *a = A;
    uint32_t n;

    if (!a)
        return 0;
    n = a->pcm_wr - a->pcm_rd;
    if (radio_tx.on || talk || !owner) {        /* half duplex; nothing over a transmission; nobody's */
        a->pcm_rd = a->pcm_wr;
        going = 0;
        return 0;
    }
    if (n < NA_FRAME) {
        going = 0;
        return 0;
    }
    if (!going && n < gather && now_ms() - a->pcm_ms < PCM_OLD_MS)
        return 0;
    if (going && ahead_ms >= AHEAD_MS)
        return 0;
    going = 1;
    for (int i = 0; i < NA_FRAME; i++)
        out[i] = a->pcm[(a->pcm_rd + (uint32_t)i) % PCM_N];
    __asm__ volatile("" ::: "memory");
    a->pcm_rd += NA_FRAME;
    return 1;
}

/* ------------------------------------------------------------ the owner's task */

int na_ptt(void)
{
    return ptt;
}

void na_talk(int on)
{
    taskENTER_CRITICAL();
    talk = on && ptt && owner;          /* let go meanwhile: it does not start */
    taskEXIT_CRITICAL();
}

int na_talking(void)
{
    return talk;
}

int na_mic(int16_t *pcm)
{
    struct na *a = A;

    if (!a || a->mic_wr - a->mic_rd < NA_FRAME)
        return 0;
    for (int i = 0; i < NA_FRAME; i++)
        pcm[i] = a->mic[(a->mic_rd + (uint32_t)i) % MIC_N];
    __asm__ volatile("" ::: "memory");
    a->mic_rd += NA_FRAME;
    return 1;
}

void na_mic_flush(void)
{
    if (A)
        A->mic_rd = A->mic_wr;
}

void na_play(enum na_owner who, const int16_t *p, int n)
{
    struct na *a = A;

    if (!a || who == NA_NONE || owner != who)
        return;
    a->pcm_ms = now_ms();
    if (a->pcm_wr - a->pcm_rd > PCM_N - (uint32_t)n) {
        lost += (uint32_t)n;
        return;
    }
    for (int i = 0; i < n; i++)
        a->pcm[(a->pcm_wr + (uint32_t)i) % PCM_N] = p[i];
    __asm__ volatile("" ::: "memory");
    a->pcm_wr += (uint32_t)n;
}

uint32_t na_lost(void)
{
    return lost;
}

/* ------------------------------------------------------------ whose they are */

int na_take(enum na_owner who, int gather_n)
{
    if (who == NA_NONE || na_other_has(who))
        return 0;
    if (!A) {
        struct na *a = heap_room(sizeof *a) ? pvPortMalloc(sizeof *a) : 0;

        if (!a)
            return 0;
        memset(a, 0, sizeof *a);
        A = a;
    }
    if (owner == who)
        return 1;
    gather = (uint32_t)(gather_n > NA_GATHER_MAX ? NA_GATHER_MAX : gather_n);
    if (radio_net_poll != na_radio_poll) {
        poll_before = radio_net_poll;
        radio_net_poll = na_radio_poll;
    }
    owner = who;
    radio_net_ptt = na_ptt_edge;        /* the PTT is the network's: never a key-up */
    return 1;
}

void na_give(enum na_owner who)
{
    if (who == NA_NONE || owner != who)
        return;
    ptt = talk = 0;                     /* the radio task's poll takes the probe off */
    radio_net_ptt = 0;                  /* the PTT back to the transmitter */
    owner = NA_NONE;
}

enum na_owner na_owner(void)
{
    return owner;
}

int na_other_has(enum na_owner who)
{
    return owner ? owner != who : radio_net_ptt != 0;
}

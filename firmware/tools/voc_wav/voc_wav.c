/*
 * voc_wav: ShackBox's AMBE vocoders (firmware/src/vocoder/) on the PC, WAV in and out, for comparing them with
 * a hardware vocoder (docs/BENCH_TINYSA.md step 8, tools/ambe_ref.py on the ThumbDV side).
 *
 *   voc_wav enc   dmr|dstar in.wav out.frames          speech -> frames
 *   voc_wav dec   dmr|dstar in.frames out.wav          frames -> speech
 *   voc_wav both  dmr|dstar in.wav out.wav [out.frames] speech -> frames -> speech
 *   voc_wav check dmr|dstar in.frames                  the bit errors our FEC decoder corrects in each frame
 *   voc_wav params dmr|dstar in.frames                 each frame's parameter indices b0..b8 and what they decode to
 *
 * dmr: AMBE+2 3600x2450 (DMR, YSF DN, NXDN, dPMR). dstar: D-STAR's AMBE 3600x2400.
 *
 * WAV: only 8000 Hz, 16-bit PCM, mono (anything else is refused with a message). Written as a plain 44-byte
 * RIFF/WAVE header + the samples, little-endian.
 *
 * Frames file: raw 9-byte frames back to back, no header, one frame each 20 ms (160 samples), exactly as
 * ShackBox's vocoder takes and gives them (firmware/src/vocoder/ambe.h, ambe_frame.c):
 *   dmr:   the 72 channel bits in DMR's air (interleaved) order, as a DMR voice burst carries them; bit i of the
 *          72 is byte i/8, bit 7 - i%8 (MSB first).
 *   dstar: the 72 channel bits in D-STAR's air (interleaved) order; bit i of the 72 is byte i/8, bit i%8 (each
 *          byte LSB first, as D-STAR sends it).
 * The ThumbDV tool (tools/ambe_ref.py --bitorder) converts the chip's own order to this one.
 *
 * The encoder's output lags its input by AMBE_ENC_DELAY frames; enc and both feed that many frames of zeros at
 * the end, so the frames file has ceil(samples / 160) frames, the first AMBE_ENC_DELAY of them belonging to the
 * start of the input (the lag is the encoder's look-ahead, not an offset in the file).
 *
 * check: decodes each frame's FEC (ambe_decode_frame / ambe_dstar_decode_frame) and counts the bits corrected.
 * Frames made by a correct encoder in our bit order, sent over no channel, need 0 corrections; frames in another
 * bit order show several in nearly every frame. Use it to pick ambe_ref.py's --bitorder.
 *
 * Build: firmware/tools/voc_wav/build.sh (gcc, in WSL or Linux). MIT, ShackBox.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ambe.h"

#define RATE 8000

static void put_le16(uint8_t *p, unsigned v)
{
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put_le32(uint8_t *p, uint32_t v)
{
    put_le16(p, v & 0xFFFF);
    put_le16(p + 2, v >> 16);
}

static unsigned le16(const uint8_t *p)
{
    return (unsigned)p[0] | (unsigned)p[1] << 8;
}

static uint32_t le32(const uint8_t *p)
{
    return le16(p) | (uint32_t)le16(p + 2) << 16;
}

/* Reads an 8 kHz 16-bit mono PCM WAV; returns the samples (malloc'd) and their count, or NULL with a message */
static int16_t *wav_read(const char *path, long *count)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "voc_wav: cannot open %s\n", path);
        return NULL;
    }
    uint8_t h[12];
    if (fread(h, 1, 12, f) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) {
        fprintf(stderr, "voc_wav: %s is not a RIFF/WAVE file\n", path);
        fclose(f);
        return NULL;
    }
    int have_fmt = 0;
    for (;;) {
        uint8_t ch[8];
        if (fread(ch, 1, 8, f) != 8) {
            fprintf(stderr, "voc_wav: %s: no data chunk\n", path);
            break;
        }
        uint32_t len = le32(ch + 4);
        if (!memcmp(ch, "fmt ", 4)) {
            uint8_t fm[40] = {0};
            if (len < 16 || len > sizeof fm || fread(fm, 1, len, f) != len) {
                fprintf(stderr, "voc_wav: %s: bad fmt chunk\n", path);
                break;
            }
            unsigned tag = le16(fm), chans = le16(fm + 2), bits = le16(fm + 14);
            uint32_t rate = le32(fm + 4);
            if (tag == 0xFFFE && len >= 26) { /* WAVE_FORMAT_EXTENSIBLE: the sub-format's first two bytes */
                tag = le16(fm + 24);
            }
            if (tag != 1 || chans != 1 || rate != RATE || bits != 16) {
                fprintf(stderr,
                        "voc_wav: %s is %s, %u channel(s), %lu Hz, %u bit; only 8000 Hz 16-bit mono PCM is taken "
                        "(convert it first, e.g. sox in.wav -r 8000 -c 1 -b 16 out.wav)\n",
                        path, tag == 1 ? "PCM" : "not PCM", chans, (unsigned long)rate, bits);
                break;
            }
            if (len & 1) {
                fgetc(f);
            }
            have_fmt = 1;
        } else if (!memcmp(ch, "data", 4)) {
            if (!have_fmt) {
                fprintf(stderr, "voc_wav: %s: data before fmt\n", path);
                break;
            }
            long n = (long)(len / 2);
            int16_t *s = malloc((size_t)(n ? n : 1) * 2);
            uint8_t *raw = malloc((size_t)(len ? len : 1));
            if (!s || !raw || fread(raw, 1, len, f) != len) {
                fprintf(stderr, "voc_wav: %s: short data chunk\n", path);
                free(s);
                free(raw);
                break;
            }
            for (long i = 0; i < n; i++) {
                s[i] = (int16_t)le16(raw + 2 * i);
            }
            free(raw);
            fclose(f);
            *count = n;
            return s;
        } else {
            if (fseek(f, (long)len + (len & 1), SEEK_CUR)) {
                break;
            }
        }
    }
    fclose(f);
    return NULL;
}

static int wav_write(const char *path, const int16_t *s, long n)
{
    FILE *f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "voc_wav: cannot write %s\n", path);
        return 1;
    }
    uint8_t h[44];
    uint32_t bytes = (uint32_t)n * 2;
    memcpy(h, "RIFF", 4);
    put_le32(h + 4, 36 + bytes);
    memcpy(h + 8, "WAVEfmt ", 8);
    put_le32(h + 16, 16);
    put_le16(h + 20, 1);        /* PCM */
    put_le16(h + 22, 1);        /* mono */
    put_le32(h + 24, RATE);
    put_le32(h + 28, RATE * 2); /* bytes a second */
    put_le16(h + 32, 2);        /* block align */
    put_le16(h + 34, 16);
    memcpy(h + 36, "data", 4);
    put_le32(h + 40, bytes);
    fwrite(h, 1, 44, f);
    for (long i = 0; i < n; i++) {
        uint8_t b[2];
        put_le16(b, (uint16_t)s[i]);
        fwrite(b, 1, 2, f);
    }
    return fclose(f) ? 1 : 0;
}

/* speech -> frames (malloc'd, 9 bytes each); returns the frame count */
static long encode(int dstar, const int16_t *s, long n, uint8_t **frames)
{
    static ambe_encoder enc;
    long nf = (n + AMBE_N - 1) / AMBE_N, got = 0;
    uint8_t *out = malloc((size_t)(nf ? nf : 1) * 9);
    if (dstar) {
        ambe_enc_init_dstar(&enc);
    } else {
        ambe_enc_init(&enc);
    }
    for (long k = 0; k < nf + AMBE_ENC_DELAY && got < nf; k++) {
        int16_t in[AMBE_N] = {0};
        for (int i = 0; i < AMBE_N; i++) {
            long j = k * AMBE_N + i;
            if (j < n) {
                in[i] = s[j];
            }
        }
        if (ambe_enc_frame(&enc, in, out + 9 * got)) {
            got++;
        }
    }
    *frames = out;
    return got;
}

static int16_t *decode(int dstar, const uint8_t *fr, long nf, int kinds[128])
{
    static ambe_decoder dec;
    int16_t *s = malloc((size_t)(nf ? nf : 1) * AMBE_N * 2);
    ambe_dec_init(&dec);
    for (long k = 0; k < nf; k++) {
        int r = dstar ? ambe_dec_frame_dstar(&dec, fr + 9 * k, s + AMBE_N * k)
                      : ambe_dec_frame(&dec, fr + 9 * k, s + AMBE_N * k);
        kinds[r & 127]++;
    }
    return s;
}

static uint8_t *frames_read(const char *path, long *nf)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "voc_wav: cannot open %s\n", path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len < 0 || len % 9) {
        fprintf(stderr, "voc_wav: %s is %ld bytes, not a whole number of 9-byte frames\n", path, len);
        fclose(f);
        return NULL;
    }
    uint8_t *b = malloc((size_t)(len ? len : 1));
    if (fread(b, 1, (size_t)len, f) != (size_t)len) {
        fprintf(stderr, "voc_wav: cannot read %s\n", path);
        free(b);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *nf = len / 9;
    return b;
}

static int frames_write(const char *path, const uint8_t *fr, long nf)
{
    FILE *f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "voc_wav: cannot write %s\n", path);
        return 1;
    }
    fwrite(fr, 9, (size_t)nf, f);
    return fclose(f) ? 1 : 0;
}

static void print_kinds(long nf, const int kinds[128])
{
    printf("decoded %ld frames: voice %d, repeat %d, erasure %d, tone %d, muted %d\n", nf, kinds['V'], kinds['R'],
           kinds['E'], kinds['T'], kinds['M']);
}

static int usage(void)
{
    fprintf(stderr, "usage: voc_wav enc   dmr|dstar in.wav out.frames\n"
                    "       voc_wav dec   dmr|dstar in.frames out.wav\n"
                    "       voc_wav both  dmr|dstar in.wav out.wav [out.frames]\n"
                    "       voc_wav check dmr|dstar in.frames\n"
                    "       voc_wav params dmr|dstar in.frames\n");
    return 2;
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        return usage();
    }
    const char *cmd = argv[1];
    int dstar;
    if (!strcmp(argv[2], "dmr")) {
        dstar = 0;
    } else if (!strcmp(argv[2], "dstar")) {
        dstar = 1;
    } else {
        return usage();
    }
    int kinds[128] = {0};

    if (!strcmp(cmd, "enc") || !strcmp(cmd, "both")) {
        if (argc != 5 && !(argc == 6 && !strcmp(cmd, "both"))) {
            return usage();
        }
        long n;
        int16_t *s = wav_read(argv[3], &n);
        if (!s) {
            return 1;
        }
        uint8_t *fr;
        long nf = encode(dstar, s, n, &fr);
        printf("%s: %ld samples (%.2f s) -> %ld frames (%s)\n", argv[3], n, n / (double)RATE, nf,
               dstar ? "D-STAR AMBE 3600x2400" : "AMBE+2 3600x2450");
        if (!strcmp(cmd, "enc")) {
            return frames_write(argv[4], fr, nf);
        }
        if (argc == 6 && frames_write(argv[5], fr, nf)) {
            return 1;
        }
        int16_t *o = decode(dstar, fr, nf, kinds);
        print_kinds(nf, kinds);
        return wav_write(argv[4], o, nf * AMBE_N);
    }
    if (!strcmp(cmd, "dec")) {
        if (argc != 5) {
            return usage();
        }
        long nf;
        uint8_t *fr = frames_read(argv[3], &nf);
        if (!fr) {
            return 1;
        }
        int16_t *o = decode(dstar, fr, nf, kinds);
        print_kinds(nf, kinds);
        return wav_write(argv[4], o, nf * AMBE_N);
    }
    if (!strcmp(cmd, "params")) {
        if (argc != 4) {
            return usage();
        }
        long nf;
        uint8_t *fr = frames_read(argv[3], &nf);
        if (!fr) {
            return 1;
        }
        static ambe_parms cur, prev;
        ambe_parms_init(&cur);
        ambe_parms_init(&prev);
        printf("# frame errs b0 b1 b2 b3 b4 b5 b6 b7 b8 f0_Hz L voiced gamma mean_log2Ml\n");
        for (long k = 0; k < nf; k++) {
            uint8_t d49[49];
            int b[9];
            int e = dstar ? ambe_dstar_decode_frame(fr + 9 * k, d49) : ambe_decode_frame(fr + 9 * k, d49);
            if (dstar) {
                ambe_dstar_unpack_b(d49, b);
            } else {
                ambe_unpack_b(d49, b);
            }
            int r = dstar ? ambe_dstar_decode_parms(d49, &cur, &prev) : ambe_decode_parms(d49, &cur, &prev);
            printf("%ld %d", k, e);
            for (int i = 0; i < 9; i++) {
                printf(" %d", b[i]);
            }
            if (r == 0) {
                int nv = 0;
                double m = 0;
                for (int l = 1; l <= cur.L; l++) {
                    nv += cur.Vl[l] != 0;
                    m += cur.log2Ml[l];
                }
                printf(" %.1f %d %d %.3f %.3f\n", cur.w0 * RATE / (2 * 3.14159265358979), cur.L, nv,
                       (double)cur.gamma, m / cur.L);
                prev = cur;
            } else {
                printf(" - - - - - kind%d\n", r);
            }
        }
        return 0;
    }
    if (!strcmp(cmd, "check")) {
        if (argc != 4) {
            return usage();
        }
        long nf, bad = 0, bits = 0;
        uint8_t *fr = frames_read(argv[3], &nf);
        if (!fr) {
            return 1;
        }
        for (long k = 0; k < nf; k++) {
            uint8_t d49[49];
            int e = dstar ? ambe_dstar_decode_frame(fr + 9 * k, d49) : ambe_decode_frame(fr + 9 * k, d49);
            bits += e;
            bad += e > 0;
        }
        printf("%ld frames, %ld with corrections, %ld bits corrected (%.2f a frame)\n", nf, bad, bits,
               nf ? bits / (double)nf : 0.0);
        printf("%s\n", nf && bad * 20 <= nf ? "looks like ShackBox's bit order"
                                            : "NOT ShackBox's bit order (or a noisy channel)");
        return 0;
    }
    return usage();
}

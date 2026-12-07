/* (Magitrac build) SQ-80 engine: the DOC 5503 oscillators. Ported from sq8l-revival src/engine/Doc.{h,cpp}
 * (SQ8L 0.91b by Siegfried Kullmann, unit mod_doc8_5 / class Cdoc; no licence, see PROVENANCE.md).
 *
 * Per voice: three wavetable oscillators on the 8-bit SQ-80 wave ROM at the DOC's own rate (38455.86 Hz),
 * mixed (with the sync / AM modes and the SQ-80 "AM bug"), resampled to 44.1 kHz by a polynomial
 * interpolator (order 0..4 by the fastest oscillator), optionally DC-blocked (15 Hz).
 *
 * Changes from SQ8L: single precision throughout (SQ8L computes in double, rounds to single, under the x87's
 * round-toward-zero); 44.1 kHz only, so the rate-dependent constants are SQ8L's own values for 44100
 * (sq80_doc.c); no MTS-ESP clock and no reverse playback (sq8l-revival additions); the ROM is read through
 * a table pointer per oscillator (sq80_rom_region, the wave cache on the FM-1). */
#ifndef SQ80_DOC_H
#define SQ80_DOC_H
#include <stdint.h>

typedef struct {                 /* written by the voice logic (DocOscParams) */
    int32_t enabled;             /* -1 on, 0 off */
    int32_t wave;                /* 0..74 (>= 75: silent); >= 54 one-shot */
    int32_t level;               /* 0..0x7f00 */
    int32_t semitone;            /* octave * 12 + semitone */
    int32_t fine;                /* 1/32 semitone */
    int32_t pitchMod;            /* 1/256 semitone */
} sq80_oscp_t;

typedef struct {                 /* DocVoiceParams */
    sq80_oscp_t osc[3];
    int32_t init, resetPhase, newNote, forceRecalc;
    int32_t linkedSlot;          /* voice index + 1 whose phases the next init update copies, 0 none */
    int32_t waveKey, pitchKey;
    int32_t amMode, sync, amBug;
    int32_t levelSmoothing;      /* 1 EMU, 2 FAST, other none */
    int32_t dcBlock;
} sq80_docp_t;

typedef struct {                 /* DocOsc */
    int32_t enabled, valid, wave, semitone, fine;
    int32_t pitch, modPitch, pitchMod, level, halted;
    float ampTarget, amp, levelCur, levelPrev;
    uint32_t bank, page, address;
    int32_t sizeLog2, resolution;
    uint32_t accMask;
    int32_t shift;
    uint32_t acc, freq;
    int32_t wrapped, mode, amBug;
    const uint8_t *tbl;          /* the wavesample (ROM at address), 0 = not available: silent */
} sq80_osc_t;

typedef struct {                 /* DocVoice */
    sq80_osc_t osc[3];
    int32_t amMode, ditherIndex, interpOrder;
    uint32_t phase, prevPhase;
    float hist[4], coef[4];
    int32_t dcBlock;
    float dcX1, dcX2, dcY1, dcY2;
    int32_t waveKey, pitchKey, smoothMode;
} sq80_docv_t;

#define SQ80_DOC_RELEASE 3087    /* Round(0.07 s * 44100): read by the voice logic */

/* the wavesample at ROM address (bank << 16 | page << 8), 1 << sizeLog2 bytes: provided by the host
 * (the RAM wave cache on the FM-1; may return 0 while it is fetched: the oscillator stays silent) */
const uint8_t *sq80_rom_region(uint32_t address, int32_t sizeLog2);

void sq80_doc_region(int32_t k, int32_t wave, int32_t semitone, uint32_t *address, int32_t *sizeLog2, uint8_t *waveReg);
void sq80_doc_reset(sq80_docv_t *vc, sq80_docp_t *p);
void sq80_doc_start(sq80_docp_t *p, int32_t key, int32_t linked, int32_t newNote, int32_t resetPhase);
void sq80_doc_set_keys(sq80_docv_t *vc, sq80_docp_t *p, sq80_docv_t *all, int32_t key, int waveKeyToo);
void sq80_doc_stop(sq80_docv_t *vc);
void sq80_doc_update(sq80_docv_t *vc, sq80_docp_t *p, sq80_docv_t *all);   /* control rate */
void sq80_doc_interpolate_levels(sq80_docv_t *vc);                        /* control rate */
float sq80_doc_render(sq80_docv_t *vc);                                   /* one 44.1 kHz sample */
void sq80_doc_render_block(sq80_docv_t *vc, float *buf, uint32_t n);        /* n samples (sq80_doc_render's) */

#endif

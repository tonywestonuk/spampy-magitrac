/* (Magitrac build) SQ-80 engine: the 4-pole lowpass with resonance. Ported from sq8l-revival
 * src/engine/FilterSQ.{h,cpp} (SQ8L 0.91b by Siegfried Kullmann, unit mod_filter4_31 / CfilterSQ; no licence,
 * see PROVENANCE.md). Single precision; 44.1 kHz; SQ8L's 64 KB coefficient table rebuilt from its separable
 * parts (sq80_derived.h, tools/sq80/gen_derived.cpp). */
#ifndef SQ80_FILTER_H
#define SQ80_FILTER_H
#include <stdint.h>
typedef struct {
    int32_t cutoff, reso, keyParam;  /* 0..255, 0..31, -1..63 */
    float gain;                      /* smoothed output gain */
    float stage[5];                  /* stage[0] = input after feedback */
    float g, k, p;                   /* (1 + p) / 2, feedback (smoothed), pole (smoothed) */
    float kTarget, pTarget, gainTarget;   /* premultiplied by the smoothing's (1 - a) */
} sq80_filt_t;
void sq80_filt_init(sq80_filt_t *f);                                    /* FUN_0045ef38 */
void sq80_filt_copy(sq80_filt_t *f, const sq80_filt_t *o);              /* copyStateFrom (o = 0: clear) */
void sq80_filt_set(sq80_filt_t *f, int32_t c, int32_t r, int immediate);
void sq80_filt_set_cutoff(sq80_filt_t *f, int32_t c, int immediate);
void sq80_filt_set_reso(sq80_filt_t *f, int32_t r, int immediate);
void sq80_filt_set_key(sq80_filt_t *f, int32_t v);                      /* FUN_0045f560 */
float sq80_filt_process(sq80_filt_t *f, float x);                       /* FUN_0045f578 */
void sq80_filt_block(sq80_filt_t *f, float *buf, uint32_t n);           /* n samples in place */
#endif

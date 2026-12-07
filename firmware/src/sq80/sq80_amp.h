/* (Magitrac build) SQ-80 engine: the final amplifier (DCA4: level, pan, saturation, ramps). Ported from
 * sq8l-revival src/engine/Amp.{h,cpp} (SQ8L 0.91b by Siegfried Kullmann, unit mod_amp4_13 / Camp; no
 * licence, see PROVENANCE.md). Single precision; 44.1 kHz. */
#ifndef SQ80_AMP_H
#define SQ80_AMP_H
#include <stdint.h>
typedef struct {
    float volL, volR, stepL, stepR;
    int32_t rampCount;           /* ramp samples left, runs on below 0 (the voice's release tail reads it) */
    int32_t satIndex;            /* -1 off */
    float satThreshold, satCubic, satLinear, satGain;
    float targetL, targetR;
    int32_t rampLength;
    float rampStep;
    int32_t level, pan, smoothing, levelAcc, smoothA, smoothB;
} sq80_amp_t;
void sq80_amp_init(sq80_amp_t *a);
void sq80_amp_set_ramp(sq80_amp_t *a, float seconds);
void sq80_amp_set_saturation(sq80_amp_t *a, int32_t sat);
void sq80_amp_set_smoothing(sq80_amp_t *a, int32_t amount);
void sq80_amp_set_level_pan(sq80_amp_t *a, int32_t level, int32_t pan, float gain, int immediate);
void sq80_amp_start(sq80_amp_t *a, const sq80_amp_t *from);
/* one sample into acc[0] (left) and acc[1] (right); fade 1 = none */
void sq80_amp_process(sq80_amp_t *a, float x, float *acc, float fade);
#endif

/* (Magitrac build) SQ-80 engine: the final amplifier. Ported from sq8l-revival src/engine/Amp.cpp (SQ8L 0.91b
 * by Siegfried Kullmann; no licence, see PROVENANCE.md). */
#include "sq80_amp.h"
#include "sq80_tables.h"
#include "sq80_derived.h"

#define A_SQRT2 0x1.6a09e6p+0f
#define A_SATSCALE 0x1.0f876cp+0f      /* 3 / (2 sqrt 2) */
#define A_SIXTH 0x1.555556p-3f
#define A_GAINSCALE 0x1.3a415fp+0f     /* 1.22756 */
#define A_MINTARGET 0x1.0c6f7ap-20f
#define A_SR 44100.0f

SQ80_FN void sq80_amp_set_ramp(sq80_amp_t *a, float seconds)   /* setRampTime + setRampLength */
{
    int32_t n = seconds > 0.0f ? (int32_t)(seconds * A_SR) : 0;   /* the original rounds toward zero here */
    if (n > 0) {
        a->rampLength = n;
        a->rampStep = 1.0f / (float)n;
    } else {
        a->rampLength = 0;
        a->rampStep = 0.0f;
    }
}

SQ80_FN void sq80_amp_set_saturation(sq80_amp_t *a, int32_t sat)
{
    int32_t idx = -1;
    float drive;
    if (sat >= 0) {
        idx = (int32_t)((uint32_t)sat * 4u + 1u);
        if (idx >= 63)
            idx = 63;
    }
    a->satIndex = idx;
    drive = SQ80_AmpSat[idx + 1][0];
    a->satThreshold = A_SQRT2 / drive;
    a->satGain = SQ80_AmpSat[idx + 1][1];
    a->satCubic = -(drive * drive * drive * A_SATSCALE * A_SIXTH);
    a->satLinear = drive * A_SATSCALE;
}

SQ80_FN void sq80_amp_set_smoothing(sq80_amp_t *a, int32_t amount)
{
    uint32_t d;
    int32_t k;
    if (amount <= 0) {
        a->smoothing = 0;
        return;
    }
    if (amount >= 256)
        amount = 255;
    d = (uint32_t)(255 - amount);
    k = 255 - (int32_t)((d * d) >> 8);
    a->smoothing = k;
    a->smoothA = k;
    a->smoothB = 256 - k;
}

SQ80_FN void sq80_amp_init(sq80_amp_t *a)
{
    uint8_t *b = (uint8_t *)a;
    uint32_t i;
    for (i = 0; i < sizeof *a; i++)
        b[i] = 0;
    sq80_amp_set_ramp(a, 0.0f);
    sq80_amp_set_saturation(a, 0);
}

SQ80_FN static void a_update_level(sq80_amp_t *a, int32_t lvl, int32_t p, int immediate)
{
    lvl = lvl > 255 ? 255 : (lvl < 0 ? 0 : lvl);
    p = p > 63 ? 63 : (p < -63 ? -63 : p);
    if (a->smoothing <= 0) {
        a->level = lvl;
    } else if (!immediate) {                 /* one pole in 24.8 fixed point, wrapping like IMUL */
        int32_t v = (int32_t)((uint32_t)a->levelAcc * (uint32_t)a->smoothA + (((uint32_t)lvl * (uint32_t)a->smoothB) << 8));
        v /= 256;
        a->levelAcc = v;
        v /= 256;
        a->level = v < 0 ? 0 : (v > 255 ? 255 : v);
    } else {
        a->levelAcc = lvl << 8;
        a->level = lvl;
    }
    a->pan = p;
}

SQ80_FN void sq80_amp_set_level_pan(sq80_amp_t *a, int32_t lvl, int32_t p, float gain, int immediate)
{
    float g, s;
    a_update_level(a, lvl, p, immediate);
    g = A_GAINSCALE * a->satGain * gain;
    if (!immediate && a->rampCount < 0) {
        a->volL = a->targetL;
        a->volR = a->targetR;
    }
    s = SQ80_AmpShape[a->level] * g;
    a->targetL = SQ80_AmpPan[a->pan + 63][0] * s;
    a->targetR = SQ80_AmpPan[a->pan + 63][1] * s;
    if (a->targetL <= A_MINTARGET)
        a->targetL = A_MINTARGET;
    if (a->targetR <= A_MINTARGET)
        a->targetR = A_MINTARGET;
    if (immediate) {
        a->volL = a->targetL;
        a->volR = a->targetR;
        a->stepL = 0.0f;
        a->stepR = 0.0f;
        a->rampCount = 0;
    } else {
        a->stepL = (a->targetL - a->volL) * a->rampStep;
        a->stepR = (a->targetR - a->volR) * a->rampStep;
        a->volL = a->volL + a->stepL;
        a->volR = a->volR + a->stepR;
        a->rampCount = a->rampLength;
    }
}

SQ80_FN void sq80_amp_start(sq80_amp_t *a, const sq80_amp_t *o)
{
    if (!o) {
        sq80_amp_set_level_pan(a, 0, a->pan, 1.0f, 1);
        return;
    }
    a->level = o->level;
    a->pan = o->pan;
    a->smoothing = o->smoothing;
    a->levelAcc = o->levelAcc;
    a->smoothA = o->smoothA;
    a->smoothB = o->smoothB;
    a->satIndex = o->satIndex;
    a->satThreshold = o->satThreshold;
    a->satCubic = o->satCubic;
    a->satLinear = o->satLinear;
    a->satGain = o->satGain;
    a->volL = o->volL;
    a->volR = o->volR;
    a->targetL = o->targetL;
    a->targetR = o->targetR;
    a->stepL = o->stepR;                     /* sic: the original copies the right step into both */
    a->stepR = o->stepR;
    a->rampCount = o->rampCount;
    a->rampLength = o->rampLength;
    a->rampStep = o->rampStep;
}

SQ80_FN void sq80_amp_process(sq80_amp_t *a, float x, float *acc, float fade)
{
    if (a->satIndex >= 0) {
        float ax = x < 0.0f ? -x : x;
        if (!(a->satThreshold >= ax))
            x = x >= 0.0f ? 1.0f : -1.0f;
        else
            x = (ax * ax * a->satCubic + a->satLinear) * x;
    }
    x = x * fade;
    acc[0] = x * a->volL + acc[0];
    acc[1] = x * a->volR + acc[1];
    if (a->rampCount > 0) {
        a->volL = a->volL + a->stepL;
        a->volR = a->volR + a->stepR;
    }
    a->rampCount = (int32_t)((uint32_t)a->rampCount - 1u);
}

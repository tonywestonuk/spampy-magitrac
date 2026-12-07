/* (Magitrac build) SQ-80 engine: the filter. Ported from sq8l-revival src/engine/FilterSQ.cpp (SQ8L 0.91b by
 * Siegfried Kullmann; no licence, see PROVENANCE.md). */
#include "sq80_filter.h"
#include "sq80_derived.h"

#define F_RESOCOMP 1.075f

SQ80_FN static void f_apply(sq80_filt_t *f, int immediate)   /* FUN_0045f4dc */
{
    float pT = SQ80_FiltP[f->cutoff], kT = SQ80_FiltF[f->cutoff] * SQ80_ResoAmount[f->reso];
    if (immediate) {
        f->p = pT;
        f->k = kT;
        f->g = (pT + 1.0f) * 0.5f;
    }
    f->pTarget = pT * SQ80_FILT_SMOOTH_B;
    f->kTarget = kT * SQ80_FILT_SMOOTH_B;
    f->gainTarget = SQ80_ResoGain[f->reso];
    if (immediate)
        f->gain = f->gainTarget;
    f->gainTarget = f->gainTarget * SQ80_FILT_SMOOTH_B;
}

SQ80_FN static int32_t f_clamp(int32_t v, int32_t hi) { return v < 1 ? 0 : (v < hi ? v : hi); }

SQ80_FN void sq80_filt_set(sq80_filt_t *f, int32_t c, int32_t r, int immediate)
{
    f->cutoff = f_clamp(c, 255);
    f->reso = f_clamp(r, 31);
    f_apply(f, immediate);
}

SQ80_FN void sq80_filt_set_cutoff(sq80_filt_t *f, int32_t c, int immediate)
{
    f->cutoff = f_clamp(c, 255);
    f_apply(f, immediate);
}

SQ80_FN void sq80_filt_set_reso(sq80_filt_t *f, int32_t r, int immediate)
{
    f->reso = f_clamp(r, 31);
    f_apply(f, immediate);
}

SQ80_FN void sq80_filt_set_key(sq80_filt_t *f, int32_t v) { f->keyParam = v < 0 ? -1 : (v > 62 ? 63 : v); }

SQ80_FN void sq80_filt_copy(sq80_filt_t *f, const sq80_filt_t *o)
{
    int i;
    if (!o) {
        for (i = 0; i < 5; i++)
            f->stage[i] = 0.0f;
        return;
    }
    f->gain = o->gain;
    f->keyParam = o->keyParam;
    for (i = 0; i < 5; i++)
        f->stage[i] = o->stage[i];
    f->g = o->g;
    f->k = o->k;
    f->p = o->p;
    f->kTarget = o->kTarget;
    f->pTarget = o->pTarget;
    f->gainTarget = o->gainTarget;
}

SQ80_FN void sq80_filt_init(sq80_filt_t *f)
{
    f->gain = 1.0f;
    f->keyParam = -1;
    sq80_filt_set(f, 0, 0, 1);
    sq80_filt_copy(f, 0);
}

/* FUN_0045f578 over n samples in place (FM-1: a block at a time, its state in locals; the same arithmetic) */
SQ80_FN void sq80_filt_block(sq80_filt_t *f, float *buf, uint32_t n)
{
    float s0 = f->stage[0], s1 = f->stage[1], s2 = f->stage[2], s3 = f->stage[3], s4 = f->stage[4];
    float g = f->g, p = f->p, k = f->k, gain = f->gain, kT = f->kTarget, pT = f->pTarget, gT = f->gainTarget;
    uint32_t i;
    for (i = 0; i < n; i++) {
        float t = buf[i] * (k * F_RESOCOMP + 1.0f), y;
        float a4 = s3 * g - s4 * p;
        float a3 = s2 * g - s3 * p;
        float a2 = s1 * g - s2 * p;
        float a1 = s0 * g - s1 * p;
        y = t - s4 * k;
        s0 = y;
        y = y * g + a1;
        s1 = y;
        y = y * g + a2;
        s2 = y;
        y = y * g + a3;
        s3 = y;
        y = y * g + a4;
        s4 = y;
        buf[i] = y * gain;
        g = (1.0f + p) * 0.5f;
        p = p * SQ80_FILT_SMOOTH_A + pT;
        k = k * SQ80_FILT_SMOOTH_A + kT;
        gain = gain * SQ80_FILT_SMOOTH_A + gT;
    }
    f->stage[0] = s0, f->stage[1] = s1, f->stage[2] = s2, f->stage[3] = s3, f->stage[4] = s4;
    f->g = g, f->p = p, f->k = k, f->gain = gain;
}
SQ80_FN float sq80_filt_process(sq80_filt_t *f, float x)   /* one sample (SQ8L's call) */
{
    sq80_filt_block(f, &x, 1);
    return x;
}

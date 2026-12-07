/* (Magitrac build) SQ-80 engine: the glide. Ported from sq8l-revival src/engine/ModFollower.cpp and the glide
 * set-up of Master.cpp (SQ8L 0.91b by Siegfried Kullmann; no licence, see PROVENANCE.md). */
#include "sq80_foll.h"
#include "sq80_derived.h"

static inline int32_t clamp20(int32_t v) { return v > 0x7ffff ? 0x7ffff : (v < -0x7ffff ? -0x7ffff : v); }
#define NEG(a) ((int32_t)(0u - (uint32_t)(a)))

void sq80_foll_set_speed(sq80_foll_t *f, float unitsPerSecond)
{
    int32_t s = (int32_t)(unitsPerSecond * SQ80_FOLL_STEPSCALE);   /* toward zero, as the original here */
    f->stepSize = s;
    f->step = f->step < 0 ? NEG(s) : s;
}

void sq80_foll_set_target(sq80_foll_t *f, int32_t t)
{
    t = (int32_t)((uint32_t)clamp20(t) << 12);
    if (t == f->value)
        f->step = 0;
    else if (f->value < t)
        f->step = f->stepSize;
    else
        f->step = NEG(f->stepSize);
    f->target = t;
}

void sq80_foll_reset(sq80_foll_t *f, int32_t v)
{
    f->step = 0;
    f->value = (int32_t)((uint32_t)clamp20(v) << 12);
}

int32_t sq80_foll_tick(sq80_foll_t *f)
{
    if (f->value != f->target) {
        f->value = (int32_t)((uint32_t)f->value + (uint32_t)f->step);
        if (f->step >= 0) {
            if (f->target <= f->value) {
                f->value = f->target;
                f->step = 0;
            }
        } else if (f->target >= f->value) {
            f->value = f->target;
            f->step = 0;
        }
    }
    return f->value / 4096;
}

/* (Magitrac build) SQ-80 engine: the envelopes. Ported from sq8l-revival src/engine/Env.cpp (SQ8L 0.91b by
 * Siegfried Kullmann; no licence, see PROVENANCE.md). */
#include "sq80_env.h"
#include "sq80_tables.h"
#include "sq80_derived.h"

enum { R_IDLE, R_RISE, R_FALL, R_HOLD };
enum { N_DECAY, N_DECAY2, N_SUSTAIN, N_SECOND, N_FINISH };

#define ADD(a, b) ((int32_t)((uint32_t)(a) + (uint32_t)(b)))
#define SUB(a, b) ((int32_t)((uint32_t)(a) - (uint32_t)(b)))
#define MUL(a, b) ((int32_t)((uint32_t)(a) * (uint32_t)(b)))
#define SHL(a, n) ((int32_t)((uint32_t)(a) << (n)))
SQ80_FN static inline int32_t sar8(int32_t x) { return x / 256; }     /* sar with the round-toward-zero fixup */
SQ80_FN static inline int32_t sar9(int32_t x) { return x / 512; }
SQ80_FN static inline int32_t idiv(int32_t a, int32_t b) { return b == -1 ? SUB(0, a) : (b ? a / b : 0); }

SQ80_FN void sq80_env_reset(sq80_env_t *e)
{
    uint8_t *b = (uint8_t *)e;
    uint32_t i;
    for (i = 0; i < sizeof *e; i++)
        b[i] = 0;
    e->ramp = R_IDLE;
    e->next = N_DECAY;
}

SQ80_FN static void e_smoothing(sq80_env_t *e, int32_t amount)
{
    uint32_t d;
    int32_t a;
    if (amount <= 0) {
        e->smoothing = 0;
        return;
    }
    if (amount >= 256)
        amount = 255;
    d = (uint32_t)(255 - amount);
    a = 255 - (int32_t)((d * d) >> 8);
    e->smoothing = a;
    e->smoothA = a;
    e->smoothB = 256 - a;
}

SQ80_FN static void e_segment(sq80_env_t *e, int32_t tgt, int32_t t)
{
    int32_t n, diff;
    e->target = tgt;
    t = t < 0 ? 0 : (t > 63 ? 63 : t);
    n = SQ80_EnvTicks[t];
    e->ticksLeft = n > 0 ? n : 1;
    diff = SUB(tgt, sar8(e->value));
    if (diff == 0) {
        e->ramp = R_HOLD;
    } else if (diff > 0) {
        e->ramp = R_RISE;
    } else {
        e->ramp = R_FALL;
        diff = SUB(0, diff);
    }
    e->step = idiv(SHL(diff, 8), e->ticksLeft);
}

SQ80_FN static void e_finish(sq80_env_t *e)
{
    e->ramp = R_IDLE;
    e->finished = 1;
    e->sustaining = 0;
}

SQ80_FN static void e_begin_release(sq80_env_t *e)
{
    if (e->secondRelease) {                  /* "R": half the level minus 12 in T4, then to 0 in time 39 */
        e->next = N_SECOND;
        e_segment(e, SUB(sar9(e->value), 0xc), e->time[3]);
        return;
    }
    e->next = N_FINISH;
    e_segment(e, 0, e->time[3]);
}

SQ80_FN static void e_next(sq80_env_t *e)
{
    int32_t t;
    switch (e->next) {
    case N_DECAY:
        e->next = N_DECAY2;
        t = SUB(e->time[1], e->timeKeyScale);
        e_segment(e, sar8(MUL(e->level[2], e->levelScale)), t < 0 ? 0 : t);
        return;
    case N_DECAY2:
        e->next = N_SUSTAIN;
        t = SUB(e->time[2], e->timeKeyScale);
        e_segment(e, sar8(MUL(e->level[3], e->levelScale)), t < 0 ? 0 : t);
        return;
    case N_SUSTAIN:
        if (e->value == 0) {
            e_finish(e);
        } else if (e->released || e->cycle) {
            e_begin_release(e);
        } else {
            e->sustaining = 1;
            e->ramp = R_IDLE;
        }
        return;
    case N_SECOND:
        e->sustaining = 0;
        e->next = N_FINISH;
        e_segment(e, 0, 0x27);
        return;
    default:
        e_finish(e);
        return;
    }
}

SQ80_FN static void e_ramp(sq80_env_t *e)
{
    switch (e->ramp) {
    case R_RISE:
        e->value = ADD(e->value, e->step);
        if (sar8(e->value) > e->target)
            e->value = ADD(SHL(e->target, 8), e->value & 0xff);
        break;
    case R_FALL:
        e->value = SUB(e->value, e->step);
        if (sar8(e->value) < e->target)
            e->value = ADD(SHL(e->target, 8), e->value & 0xff);
        break;
    case R_HOLD:
        break;
    default:
        return;
    }
    e->ticksLeft = SUB(e->ticksLeft, 1);
    if (e->ticksLeft > 0)
        return;
    e->value = ADD(SHL(e->target, 8), e->value & 0xff);
    e_next(e);
}

SQ80_FN void sq80_env_start(sq80_env_t *e, const uint8_t *rec, int32_t key, int32_t velocity, int restart, int cycle,
                    const sq80_env_t *prev)
{
    int32_t vel = velocity < 1 ? 0 : (velocity < 127 ? velocity : 127), k, lv, shape, t1Offset = 0;
    uint32_t curve, t1vVel;
    int i;
    e->cycle = (uint8_t)cycle;
    for (i = 0; i < 4; i++) {
        int32_t c = (int8_t)rec[i];
        e->level[i] = c < 0 ? (c - 1) * 2 : c * 2;
        e->time[i] = rec[7 + i] & 0x3f;
    }
    k = SHL(SUB(key, 0x24), 1);
    if (k < 0)
        k = 0;
    e->timeKeyScale = sar8(MUL((int8_t)rec[11], k));
    e->secondRelease = (int8_t)rec[10] >= 0x40;
    lv = (int8_t)rec[5];
    curve = lv < 0x40 ? SQ80_VelocityCurveLinear[vel] : SQ80_VelocityCurveExp[vel];
    e->levelScale = ADD((int32_t)(((uint32_t)lv * curve) >> 5), SHL(0x3f - lv, 2));
    shape = (int32_t)((rec[12] >> 1) & 7) - 1;
    e->shapeTable = shape >= 0 ? SQ80_EnvShapeTables + 256 * shape : 0;
    t1vVel = (uint32_t)MUL((int8_t)rec[6], vel);
    if ((rec[12] & 0x10) == 0) {             /* T1V shortens T1 */
        t1Offset = (int32_t)(t1vVel >> 7);
        e_smoothing(e, (int32_t)rec[13] << 2);
    } else {                                 /* T1V reduces the smoothing */
        e_smoothing(e, SUB((int32_t)rec[13] << 2, (int32_t)(t1vVel >> 5)));
    }
    e->ramp = R_IDLE;
    e->next = N_DECAY;
    e->smoothed = 0;
    e->output = 0;
    if (restart) {
        e->value = SHL(e->level[0], 8);
        e->smoothed = SHL(e->level[0], 8);
        e->output = e->level[0];
    } else if (prev) {                       /* prev may be e itself: smoothed / output were just zeroed */
        e->value = prev->value;
        e->smoothed = prev->smoothed;
        e->output = prev->output;
    }
    e->active = 1;
    e->sustaining = 0;
    e->released = 0;
    e->releasePending = 0;
    e->finished = 0;
    e_segment(e, sar8(MUL(e->level[1], e->levelScale)), SUB(e->time[0], t1Offset));
}

SQ80_FN void sq80_env_release(sq80_env_t *e, int pedalHeld)
{
    if (e->cycle)
        return;
    if (!pedalHeld) {
        e->released = 1;
        e->releasePending = 0;
        e_begin_release(e);
    } else {
        e->releasePending = 1;
    }
}

SQ80_FN int32_t sq80_env_shaped(const sq80_env_t *e)
{
    int32_t idx;
    if (!e->shapeTable)
        return e->output;
    if (e->levelScale == 0)
        return 0;
    idx = ADD(idiv(SHL(e->output, 8), e->levelScale), 0x80) & 0xff;
    return sar8(MUL(e->shapeTable[idx], e->levelScale));
}

SQ80_FN int32_t sq80_env_tick(sq80_env_t *e, int pedalHeld)
{
    int32_t out;
    if (!e->active)
        return 0;
    if (!pedalHeld && e->releasePending)
        sq80_env_release(e, 0);
    e_ramp(e);
    if (e->smoothing > 0) {
        e->smoothed = sar8(ADD(MUL(e->smoothed, e->smoothA), MUL(e->value, e->smoothB)));
        if (e->finished && sar8(e->smoothed) == 0) {
            e->active = 0;
            e->finished = 0;
            out = 0;
        } else {
            out = sar8(e->smoothed);
        }
    } else if (!e->finished) {
        out = sar8(e->value);
    } else {
        e->active = 0;
        e->finished = 0;
        out = 0;
    }
    e->output = out;
    if (e->shapeTable)
        out = sq80_env_shaped(e);
    return out;
}

/* (Magitrac build) SQ-80 engine: the envelopes (4 per voice). Ported from sq8l-revival src/engine/Env.{h,cpp}
 * (SQ8L 0.91b by Siegfried Kullmann, unit Csq_env; no licence, see PROVENANCE.md). Integer arithmetic as
 * the original (32-bit wrap); the segment lengths at SQ8L's standard control rate are a table
 * (SQ80_EnvTicks, tools/sq80/gen_derived.cpp). No tempo sync (an sq8l-revival addition). */
#ifndef SQ80_ENV_H
#define SQ80_ENV_H
#include <stdint.h>
typedef struct {
    int32_t level[4];            /* L0..L3, 2x or 2x(x-1) */
    int32_t time[4];             /* T1..T4 0..63 */
    int32_t levelScale, timeKeyScale;
    int32_t value, target, step, ticksLeft, output;   /* 8.8 */
    int32_t smoothing, smoothed, smoothA, smoothB;
    const int8_t *shapeTable;
    uint8_t secondRelease, cycle, active, sustaining, released, releasePending, finished;
    uint8_t ramp, next;
} sq80_env_t;
void sq80_env_reset(sq80_env_t *e);
void sq80_env_start(sq80_env_t *e, const uint8_t *rec, int32_t key, int32_t velocity, int restart, int cycle,
                    const sq80_env_t *prev);
void sq80_env_release(sq80_env_t *e, int pedalHeld);
int32_t sq80_env_tick(sq80_env_t *e, int pedalHeld);
int32_t sq80_env_shaped(const sq80_env_t *e);
#endif

/* (Magitrac build) SQ-80 engine: the glide (mod follower). Ported from sq8l-revival src/engine/ModFollower.{h,cpp}
 * (SQ8L 0.91b by Siegfried Kullmann, unit Cmod_foll; no licence, see PROVENANCE.md). */
#ifndef SQ80_FOLL_H
#define SQ80_FOLL_H
#include <stdint.h>
typedef struct {
    int32_t stepSize, value, step, target;   /* 20.12 */
} sq80_foll_t;
/* the glide speed in units (1/256 semitone) a second: ModFollower::setSpeed (single precision here) */
void sq80_foll_set_speed(sq80_foll_t *f, float unitsPerSecond);
void sq80_foll_set_target(sq80_foll_t *f, int32_t t);
void sq80_foll_reset(sq80_foll_t *f, int32_t v);
int32_t sq80_foll_tick(sq80_foll_t *f);
#endif

/* (Magitrac build) SQ-80 engine: the LFOs (4 per voice). Ported from sq8l-revival src/engine/Lfo.{h,cpp}
 * (SQ8L 0.91b by Siegfried Kullmann, unit Csq_lfo; no licence, see PROVENANCE.md). Integer arithmetic as the
 * original; its float steps at SQ8L's standard control rate, under the round-toward-zero it runs in, are
 * reproduced exactly in integers (sq80_derived.h). No tempo sync (an sq8l-revival addition). */
#ifndef SQ80_LFO_H
#define SQ80_LFO_H
#include <stdint.h>
typedef struct {
    /* inputs, written by the voice logic (LfoParams) */
    int32_t freqIn, humanIn, waveIn, level1In, level2In, delayIn, phaseIn, twinPhaseIn, amIn, delayModeIn;
    int32_t reverseIn, oneShotIn, twinIn, smoothIn;
    /* state */
    int32_t output, running, smoothCur, smoothState, smoothA, smoothB;
    uint32_t phase;
    int32_t phaseInc, phaseOffset[2], freqShift, twin, humanOffset, reverse, oneShot;
    int32_t level1Seen, level2Seen, delaySeen, delayMode, level, levelTarget, levelStep, ticks, am, wave;
    const uint8_t *waveData;
    uint32_t waveMask;
    int32_t waveShift, human, humanIndex, humanStep, humanCount, emuClock;
    uint8_t levelShift, amShift;
} sq80_lfo_t;
void sq80_lfo_init(sq80_lfo_t *l);                                   /* construct + setControlRate */
void sq80_lfo_trigger(sq80_lfo_t *l, int32_t phaseSteps, int resetPhase);
int32_t sq80_lfo_tick(sq80_lfo_t *l);
#endif

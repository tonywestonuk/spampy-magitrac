/* (Magitrac build) SQ-80 engine: the LFOs. Ported from sq8l-revival src/engine/Lfo.cpp (SQ8L 0.91b by Siegfried
 * Kullmann; no licence, see PROVENANCE.md). */
#include "sq80_lfo.h"
#include "sq80_doc.h"
#include "sq80_tables.h"
#include "sq80_derived.h"

#define ADD(a, b) ((int32_t)((uint32_t)(a) + (uint32_t)(b)))
#define SUB(a, b) ((int32_t)((uint32_t)(a) - (uint32_t)(b)))
#define MUL(a, b) ((int32_t)((uint32_t)(a) * (uint32_t)(b)))
#define NEG(a) ((int32_t)(0u - (uint32_t)(a)))
#define SHL(a, n) ((int32_t)((uint32_t)(a) << ((n) & 31)))

/* x times a float constant M 2^E, stored to a Single and rounded to an integer, both toward zero (the
 * original's x87 under round-toward-zero): the exact product cut to 24 significant bits, then to an integer.
 * Truncations onto nested grids compose, so one cut each is exact. */
SQ80_FN static int32_t rz_scale(int32_t x, uint32_t m, int e)
{
    uint64_t p = (uint64_t)(x < 0 ? 0u - (uint32_t)x : (uint32_t)x) * m;
    uint64_t t = p;
    int bits = 0;
    while (t) {
        t >>= 1;
        bits++;
    }
    if (bits > 24)
        p &= ~((1ull << (bits - 24)) - 1u);
    p = e >= 0 ? p << e : p >> -e;
    return x < 0 ? NEG((int32_t)p) : (int32_t)p;
}

/* Round(8/65 * t) under round toward zero (the 80-bit 8/65 is a hair above it: exact multiples stay whole) */
SQ80_FN static int32_t emu_steps(int32_t t)
{
    uint64_t q = (uint64_t)(t < 0 ? 0u - (uint32_t)t : (uint32_t)t) * 8u / 65u, u = q;
    int bits = 0;
    while (u) {
        u >>= 1;
        bits++;
    }
    if (bits > 24)
        q &= ~((1ull << (bits - 24)) - 1u);
    return t < 0 ? NEG((int32_t)q) : (int32_t)q;
}

SQ80_FN static void l_reset(sq80_lfo_t *l)          /* FUN_0045d1a8 */
{
    l->output = 0;
    l->running = 0;
    l->phase = 0;
    l->phaseInc = 0;
    l->humanOffset = 0;
    l->level = 0;
    l->levelTarget = 0;
    l->levelStep = 0;
    l->ticks = 0;
    l->delayMode = 0;
    l->reverse = 0;
    l->oneShot = 0;
    l->wave = 0;
    l->human = 0;
    l->humanIndex = 0;
    l->humanStep = 0;
    l->humanCount = 0;
    l->emuClock = 0;
    l->am = 0;
}

SQ80_FN void sq80_lfo_init(sq80_lfo_t *l)
{
    uint8_t *b = (uint8_t *)l;
    uint32_t i;
    for (i = 0; i < sizeof *l; i++)
        b[i] = 0;
    l_reset(l);
}

SQ80_FN static void l_delay_mode(sq80_lfo_t *l, uint8_t mode)
{
    l->level = (int32_t)((uint32_t)l->level >> (l->levelShift & 31));
    l->delayMode = mode == 1 ? 1 : 0;
    l->levelShift = SQ80_LfoLevelShift[l->delayMode];
    l->amShift = SQ80_LfoAmShift[l->delayMode];
    l->level = SHL(l->level, l->levelShift);
}

SQ80_FN static void l_smoothing(sq80_lfo_t *l, int32_t amount)
{
    uint32_t t;
    int32_t a;
    if (amount < 1) {
        l->smoothCur = 0;
        return;
    }
    l->smoothCur = amount;
    if (amount >= 0x100)
        amount = 0xff;
    t = (uint32_t)(0xff - amount);
    a = 0xff - (int32_t)((t * t) >> 8);
    l->smoothA = a;
    l->smoothB = 0x100 - a;
}

SQ80_FN void sq80_lfo_trigger(sq80_lfo_t *l, int32_t phaseSteps, int resetPhase)
{
    l->running = -1;
    if (resetPhase)
        l->phase = 0;
    if (phaseSteps != 0)
        l->phase += (uint32_t)phaseSteps << 24;
    l_delay_mode(l, (uint8_t)l->delayModeIn);
    l->level1Seen = l->level1In;
    l->level2Seen = l->level2In;
    l->delaySeen = l->delayIn;
    l->level = SHL(l->level1In, l->levelShift);
    l->levelTarget = SHL(l->level2In, l->levelShift);
    if (l->delayIn > 0 && l->level1In != l->level2In)
        l->levelStep = l->level1In < l->level2In ? l->delayIn : NEG(l->delayIn);
    else
        l->levelStep = 0;
    if (l->delayMode > 0)
        l->levelStep = rz_scale(l->levelStep, SQ80_LFO_RATIO_M, SQ80_LFO_RATIO_E);
    l->ticks = 0;
    l->emuClock = 0;
    l->am = 0;
    l->humanOffset = 0;
    l->reverse = l->reverseIn;
    l->oneShot = l->oneShotIn;
    l->wave = 0;
    l->freqShift = 0;
    l->humanIndex &= 0xff;
    if (l->humanIn < 2) {
        l->humanStep = 0;
        l->humanCount = 0;
        if (l->humanIndex >= 0x80)
            l->humanIndex -= 0x80;
    }
    l->output = 0;
    l->smoothCur = 0;
}

SQ80_FN static int32_t l_increment(const sq80_lfo_t *l, int32_t freq)   /* FUN_0045d110 */
{
    uint32_t f = (uint32_t)freq;
    int neg = freq < 0;
    int32_t r;
    if (neg)
        f = 0u - f;
    if ((int32_t)f < 0x700)                  /* linear below FREQ 7 */
        r = rz_scale((int32_t)(f << 14), SQ80_LFO_RLOW_M, SQ80_LFO_RLOW_E);
    else if ((int32_t)f < 0x8600)
        r = rz_scale((int32_t)((f - 0x600) << 14), SQ80_LFO_RATIO_M, SQ80_LFO_RATIO_E);
    else
        r = SQ80_LFO_MAXINC;
    if ((l->reverse > 0) != neg)
        r = NEG(r);
    return r;
}

SQ80_FN static void l_update(sq80_lfo_t *l)          /* FUN_0045d3e0 */
{
    l->am = l->amIn;
    if (l->level1In != l->level1Seen || l->level2In != l->level2Seen || l->delayIn != l->delaySeen ||
        l->delayModeIn != l->delayMode) {    /* the fade (delay), redone when L1, L2, DELAY or its mode change */
        int32_t l1 = l->level1In;
        l_delay_mode(l, (uint8_t)l->delayModeIn);
        l->levelTarget = SHL(l->level2In, l->levelShift);
        if (l->level2In == l1 || l->delayIn <= 0) {
            l->levelStep = 0;
            if (l->delayIn <= 0)
                l->level = SHL(l->level1In, l->levelShift);
        } else if (l1 <= l->level2In) {
            if (l->delayMode <= 0)
                l->level = ADD(emu_steps(MUL(l->ticks, l->delayIn)), SHL(l1, l->levelShift));
            else
                l->level = ADD(SHL(l1, l->levelShift), MUL(l->ticks, l->delayIn));
            if (l->levelTarget > l->level) {
                l->levelStep = l->delayMode > 0 ? rz_scale(l->delayIn, SQ80_LFO_RATIO_M, SQ80_LFO_RATIO_E) : l->delayIn;
            } else {
                l->level = l->levelTarget;
                l->levelStep = 0;
            }
        } else {
            if (l->delayMode <= 0)
                l->level = SUB(SHL(l1, l->levelShift), emu_steps(MUL(l->ticks, l->delayIn)));
            else
                l->level = SUB(SHL(l1, l->levelShift), MUL(l->ticks, l->delayIn));
            if (l->levelTarget < l->level) {
                l->levelStep = l->delayMode > 0 ? NEG(rz_scale(l->delayIn, SQ80_LFO_RATIO_M, SQ80_LFO_RATIO_E))
                                                : NEG(l->delayIn);
            } else {
                l->level = l->levelTarget;
                l->levelStep = 0;
            }
        }
        l->level1Seen = l->level1In;
        l->level2Seen = l->level2In;
        l->delaySeen = l->delayIn;
    }
    if (l->waveIn != l->wave) {              /* the waveform */
        l->wave = l->waveIn;
        if (l->waveIn < 5) {
            l->freqShift = 0;
        } else if (l->waveIn < 0x4b) {       /* a wave of the ROM */
            int32_t i = l->waveIn - 5, sizeLog2 = 0;
            l->waveData = 0;
            if (i <= 0x45) {
                const uint8_t *p = SQ80_LfoWaveParams + 4 * i;
                uint32_t k = p[1] > 127 ? 127u : p[1], page = 0, wr = 0;
                if ((uint32_t)p[0] < 75u) {  /* (else the original reads page 0, waveReg 0) */
                    const uint8_t *rec = SQ80_WaveSampleRecords + 4 * SQ80_WaveKeyMap[(uint32_t)p[0] * 16 + (k >> 3)];
                    page = rec[0];
                    wr = rec[1];
                }
                sizeLog2 = (int32_t)((wr >> 3) & 7) + 8;
                l->waveData = sq80_rom_region(((((wr & 0x40u) >> 5) | (wr >> 7)) << 16 | page << 8) & 0x3ffffu, sizeLog2);
            }
            if (!l->waveData) {
                l->wave = 0;
                l->freqShift = 0;
            } else {
                l->waveMask = (1u << ((uint32_t)sizeLog2 & 31)) - 1u;
                l->waveShift = 30 - sizeLog2;
                l->freqShift = SQ80_LfoWaveParams[4 * i + 2];
            }
        } else {                             /* a shaping table */
            int32_t i = l->waveIn - 0x4b;
            l->freqShift = 0;
            if (i < 8)
                l->waveData = (const uint8_t *)SQ80_LfoShapeTables + 256 * i;
            else
                l->wave = 0;
        }
    }
    l->reverse = l->reverseIn;
    if (l->oneShotIn != l->oneShot) {
        l->oneShot = l->oneShotIn;
        l->running = -1;
    }
    if (l->human <= 0) {                     /* the increment, humanised (by the previous tick's mode) */
        l->phaseInc = l_increment(l, l->freqIn);
    } else if (l->human == 1) {              /* SQ-80: none below FREQ 7 */
        uint32_t base = (uint32_t)l->freqIn >> 8, hz = (uint32_t)ADD(l->freqIn, l->humanOffset) >> 8;
        if ((int32_t)base < 7)
            l->phaseInc = l_increment(l, l->freqIn);
        else if ((int32_t)hz < 7)
            l->phaseInc = 0;
        else
            l->phaseInc = l_increment(l, ADD(l->freqIn, l->humanOffset));
    } else {
        l->phaseInc = l_increment(l, ADD(l->freqIn, l->humanOffset));
    }
    if (l->freqShift > 0) {
        uint32_t n = (uint32_t)l->freqShift & 31;
        if (l->phaseInc >= 0)
            l->phaseInc = (int32_t)((uint32_t)l->phaseInc >> n);
        else
            l->phaseInc = NEG((int32_t)((uint32_t)NEG(l->phaseInc) >> n));
    }
    l->phaseOffset[0] = SHL(l->phaseIn, 14);
    if (l->twinIn <= 0) {
        l->twin = 0;
    } else {
        l->phaseOffset[1] = SHL(l->twinPhaseIn, 14);
        l->twin = 1;
    }
    if (l->reverse > 0 || l->phaseInc < 0) {
        l->phaseOffset[0] = NEG(l->phaseOffset[0]);
        l->phaseOffset[1] = NEG(l->phaseOffset[1]);   /* also with twin off (flips every tick) */
    }
    if (l->humanIn != l->human) {
        l->human = l->humanIn;
        l->humanOffset = 0;
        l->humanStep = 0;
        l->humanCount = 0;
    }
    if (l->smoothIn != l->smoothCur)
        l_smoothing(l, l->smoothIn);
}

SQ80_FN static int32_t l_step(sq80_lfo_t *l)         /* FUN_0045d824 */
{
    uint8_t s[2] = {0, 0};
    int32_t j, amp, out, emuStep;
    int8_t v;
    if (l->running == 0)
        return l->output;
    for (j = 0; j <= l->twin && j < 2; j++) {
        uint32_t ph = (uint32_t)l->phaseOffset[j] + l->phase;
        uint8_t b = (uint8_t)(ph >> 22), r;
        int pos = (int8_t)b >= 0;
        switch ((uint32_t)l->wave) {
        case 0:
            r = (uint8_t)(((pos ? b : (uint8_t)~b) - 0x40) * 2);
            break;
        case 1:
            r = (uint8_t)(b + 0x80);
            break;
        case 2:
            r = pos ? 0x7f : 0x00;
            break;
        case 3:
            r = (uint8_t)SQ80_LfoNoise[(int8_t)b + 128];
            break;
        case 4:
            r = pos ? 0x7f : 0x81;
            break;
        default:
            if (l->wave < 0x4b) {
                uint8_t w = l->waveData[(ph >> ((uint32_t)l->waveShift & 31)) & l->waveMask];
                r = w ? (uint8_t)(w - 0x80) : 0;
            } else {
                r = l->waveData[(ph >> 22) & 0xff];
            }
            break;
        }
        s[j] = r;
    }
    v = (int8_t)s[0];
    if (l->twin > 0) {
        int32_t d = (int32_t)(int8_t)s[0] - (int8_t)s[1];
        v = d <= -127 ? -127 : (d >= 127 ? 127 : (int8_t)d);
    }
    if (l->smoothCur > 0) {                  /* one pole, before the amplitude */
        int32_t e = ADD(MUL(l->smoothState, l->smoothA), SHL(MUL(v, l->smoothB), 8));
        if (e < 0)
            e = ADD(e, 0xff);
        e >>= 8;
        l->smoothState = e;
        if (e < 0)
            e = ADD(e, 0xff);
        e >>= 8;
        v = (int8_t)(uint8_t)e;
    }
    amp = ADD(SHL(l->am, l->amShift), l->level);
    if (amp <= 0) {
        out = 0;
    } else if (l->delayMode == 0) {
        int32_t p = MUL(v, amp);
        if (p < 0)
            p = ADD(p, 0xff);
        out = p >> 8;
    } else {
        int32_t p = MUL(v, amp);
        if (p < 0)
            p = ADD(p, 0x7ff);
        out = p >> 11;
    }
    l->phase += (uint32_t)l->phaseInc;
    if (l->oneShot > 0 && l->phase > 0x40000000u)
        l->running = 0;
    if (l->emuClock <= 0) {                  /* EMU steps: the SQ-80's coarse LFO update */
        l->emuClock = ADD(l->emuClock, SQ80_LFO_EMUPERIOD);
        emuStep = 1;
    } else {
        l->emuClock = SUB(l->emuClock, 0x400);
        emuStep = 0;
    }
    if (l->delayMode > 0 || emuStep) {
        if (l->levelStep != 0) {
            l->level = ADD(l->level, l->levelStep);
            if (l->levelStep > 0 ? l->levelTarget <= l->level : l->levelTarget >= l->level) {
                l->level = l->levelTarget;
                l->levelStep = 0;
            }
        }
        if (l->ticks < 0x7fffffff)
            l->ticks++;
    }
    if (l->human > 0 && emuStep) {           /* humanising: a random walk of the frequency */
        if (l->human > 1 || l->levelStep == 0) {
            int8_t c = SQ80_LfoHumanize[(int8_t)(uint8_t)l->humanIndex + 128];
            if (c != 0) {
                if (l->humanCount > 0)
                    l->humanOffset = ADD(l->humanOffset, MUL(l->humanStep, l->humanCount));
                l->humanStep = c * 256;
                l->humanCount = l->human > 2 ? SHL(1, (uint32_t)(l->human - 2)) : 1;
            }
            if (l->humanCount > 0) {
                l->humanOffset = ADD(l->humanOffset, l->humanStep);
                l->humanCount--;
            }
        }
        l->humanIndex = ADD(l->humanIndex, 1);
    }
    l->output = out;
    return out;
}

SQ80_FN int32_t sq80_lfo_tick(sq80_lfo_t *l)
{
    l_update(l);
    return l_step(l);
}

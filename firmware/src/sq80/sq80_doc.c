/* (Magitrac build) SQ-80 engine: the DOC 5503 oscillators. Ported from sq8l-revival src/engine/Doc.cpp
 * (SQ8L 0.91b by Siegfried Kullmann; no licence, see PROVENANCE.md). Comments with FUN_ names point at the
 * original's functions as sq8l-revival documents them (docs/modules/doc.md). */
#include "sq80_doc.h"
#include "sq80_tables.h"

/* SQ8L's own values at 44100 Hz (Doc::setSampleRate / computeSmoothing / computeDcBlocker / initConstants) */
#define D_PHASEINC 936318848u               /* Trunc(docRate / 44100 * 2^30) */
#define D_SMOOTH_POLE 0x1.e29d2cp-1f        /* 0.01 ^ (1 / (0.002 * docRate + 1)) */
#define D_SMOOTH_GAIN 0x1.d62d4p-5f
#define D_AMSMOOTH_POLE 0x1.2d67d8p-1f      /* the same for 0.2 ms (AM path) */
#define D_AMSMOOTH_GAIN 0x1.a5305p-2f
#define D_DCB0 0x1.ff3a12p-1f               /* RBJ high-pass, 15 Hz, Q 1/1.41422: b0 (b1 = -2 b0, b2 = b0) */
#define D_DCC1 (-0x1.8c28p-9f)              /* -a1 - 2 (a1 = -0x1.ff39ecp+0), exact */
#define D_DCC2 0x1.8b8ep-9f                 /* 1 - a2 (a2 = 0x1.fe7472p-1), exact */
#define D_DITHER 0x1.b7cdfep-34f            /* +-1e-10, alternating (anti-denormal) */
#define D_PHASESCALE 0x1p-30f
#define D_JUMP 0x1.0624dep-10f              /* 0.001 */
#define D_AMSCALE 0x1.359e7p-8f
#define D_AMOFFSET 0x1.99999ap-2f           /* 0.4 */
#define D_SAMPLESCALE 0x1.020408p-7f        /* 1/127 */
#define K1_6 0x1.555556p-3f
#define K1_9 0x1.c71c72p-4f
#define K1_18 0x1.c71c72p-5f
#define K5_3 0x1.aaaaaap+0f
#define K11_36 0x1.38e38ep-2f
#define K11_6 0x1.d55556p+0f
#define K85_36 0x1.2e38e4p+1f
#define D_ROMMASK 0x3ffffu
#define D_PHASEMASK 0x3fffffffu

static const float D_INTERP_THR[3] = {576717.0f, 1631846.0f, 6918636.0f};   /* order by table step rate */

SQ80_FN static inline int32_t d_add32(int32_t a, int32_t b) { return (int32_t)((uint32_t)a + (uint32_t)b); }
SQ80_FN static inline float d_fabs(float x) { return x < 0.0f ? -x : x; }

SQ80_FN static uint32_t d_pitch_to_freq(int32_t pitch)       /* unit docPitch (FUN_0045b8b4) */
{
    uint32_t i;
    int odd;
    while (pitch >= 0x8000)
        pitch -= 0xc00;                                /* above the table: down by octaves */
    i = pitch <= 0 ? 0u : (uint32_t)pitch >> 3;        /* 1/32 semitone */
    odd = (i & 1u) != 0;
    i >>= 1;                                           /* 1/16 semitone index */
    if (i >= 0x800u)
        return SQ80_DocPitchTable[0x7ff];
    if (!odd)
        return SQ80_DocPitchTable[i];
    return ((uint32_t)SQ80_DocPitchTable[i] + SQ80_DocPitchTable[i + 1]) >> 1;
}

SQ80_FN static float d_level_to_amp(int32_t level)           /* FUN_0045c568 */
{
    int32_t i, frac, j;
    float f, a;
    if (level <= 0)
        return SQ80_DocLevelTable[0];
    i = level >> 7;
    if (i > 255)
        i = 255;
    frac = level & 0x7f;
    if (frac <= 0)
        return SQ80_DocLevelTable[i];
    f = (float)frac * D_SAMPLESCALE;
    j = i + 1 > 255 ? 255 : i + 1;
    a = SQ80_DocLevelTable[i];
    return (SQ80_DocLevelTable[j] - a) * f + a;
}

SQ80_FN static void d_set_amp_target(sq80_docv_t *vc, int osc, float level)   /* FUN_0045c5ec */
{
    float gain = (osc == 1 && vc->amMode == 1) ? D_AMSMOOTH_GAIN : D_SMOOTH_GAIN;
    vc->osc[osc].ampTarget = level * gain;
}

/* wavesample record, octave normalisation and pitch (FUN_0045c49c with FUN_00455f0c and FUN_0045c470) */
SQ80_FN static void d_compute_pitch(int32_t waveKey, int32_t pitchKey, int32_t *pitch, uint8_t *waveReg, uint8_t *page,
                            int32_t wave, int32_t fine, int32_t semitone)
{
    uint8_t pg = 0, wr = 0;
    int32_t semiOfs = 0, fineOfs = 0, s;
    if ((uint32_t)wave < 75u) {
        int32_t k = d_add32(waveKey, semitone);
        const uint8_t *rec;
        k = k < 0 ? 0 : (k > 127 ? 127 : k);
        rec = SQ80_WaveSampleRecords + 4 * SQ80_WaveKeyMap[wave * 16 + (k >> 3)];
        pg = rec[0];
        wr = rec[1];
        semiOfs = (int8_t)rec[2];
        fineOfs = rec[3];
    }
    *page = pg;
    s = d_add32(d_add32(semitone, semiOfs), 12);        /* into 12..35 by octaves, moving the resolution */
    if (s < 12) {
        int n;
        for (n = 0; n < 3; n++) {
            wr++;
            s = d_add32(s, 12);
            if (s >= 12)
                break;
        }
    } else if (s >= 36) {
        wr--;
        s -= 12;
    }
    *waveReg = wr;
    *pitch = (int32_t)(((uint32_t)pitchKey + (uint32_t)s) * 256u + (uint32_t)fine * 8u + (uint32_t)fineOfs);
}

/* (not in SQ8L: for the host's wave cache) the ROM region an oscillator of this wave and semitone reads at
 * wave key k, as sq80_doc_update finds it; the wave register too (its bit 7 is bank bit 0, the SQ-80 AM bug's) */
SQ80_FN void sq80_doc_region(int32_t k, int32_t wave, int32_t semitone, uint32_t *address, int32_t *sizeLog2, uint8_t *waveReg)
{
    int32_t pitch;
    uint8_t wr, pg;
    d_compute_pitch(k, k, &pitch, &wr, &pg, wave, 0, semitone);
    *waveReg = wr;
    *sizeLog2 = ((wr >> 3) & 7) + 8;
    *address = ((((uint32_t)wr & 0x40u) >> 5) | ((uint32_t)wr >> 7)) << 16 | (uint32_t)pg << 8;
}

SQ80_FN void sq80_doc_reset(sq80_docv_t *vc, sq80_docp_t *p)    /* FUN_0045bb54 */
{
    int i;
    uint8_t *b = (uint8_t *)vc;
    uint32_t k;
    for (k = 0; k < sizeof *vc; k++)
        b[k] = 0;
    b = (uint8_t *)p;
    for (k = 0; k < sizeof *p; k++)
        b[k] = 0;
    vc->smoothMode = 2;
    for (i = 0; i < 3; i++) {
        sq80_osc_t *o = &vc->osc[i];
        o->levelCur = d_level_to_amp(0);
        o->levelPrev = o->levelCur;
        o->amp = o->levelCur;
        d_set_amp_target(vc, i, o->levelCur);
        o->halted = -1;
    }
}

SQ80_FN void sq80_doc_start(sq80_docp_t *p, int32_t key, int32_t linked, int32_t newNote, int32_t resetPhase)   /* FUN_0045bcd0 */
{
    int i;
    p->init = -1;
    p->resetPhase = resetPhase;
    p->newNote = newNote;
    p->forceRecalc = -1;
    p->linkedSlot = linked < 0 ? 0 : linked + 1;
    p->waveKey = key;
    p->pitchKey = key;
    for (i = 0; i < 3; i++)
        p->osc[i].pitchMod = 0;
}

SQ80_FN void sq80_doc_set_keys(sq80_docv_t *vc, sq80_docp_t *p, sq80_docv_t *all, int32_t key, int waveKeyToo)   /* FUN_0045bd44 */
{
    if (waveKeyToo) {
        p->waveKey = key;
        p->forceRecalc = -1;
    }
    p->pitchKey = key;
    sq80_doc_update(vc, p, all);
}

SQ80_FN void sq80_doc_stop(sq80_docv_t *vc)                   /* FUN_0045bd78 */
{
    int i;
    for (i = 0; i < 3; i++)
        vc->osc[i].halted = -1;
    vc->interpOrder = 0;
}

SQ80_FN void sq80_doc_update(sq80_docv_t *vc, sq80_docp_t *p, sq80_docv_t *all)   /* FUN_0045bda4 */
{
    int i, keyChanged, j;
    uint8_t osc0WaveReg = 0;
    uint32_t maxRate = 0;
    int32_t order;
    if (p->amMode == 1) {                              /* AM needs both oscillators of the pair at full level */
        p->osc[0].enabled = -1;
        p->osc[0].level = 0x7f00;
        p->osc[1].enabled = -1;
        p->osc[1].level = 0x7f00;
    }
    vc->amMode = p->amMode;
    if (p->newNote != 0) {
        if (p->dcBlock > 0) {
            vc->dcX1 = vc->dcX2 = vc->dcY1 = vc->dcY2 = 0;
            vc->dcBlock = p->dcBlock;
        } else {
            vc->dcBlock = 0;
        }
    }
    keyChanged = p->forceRecalc != 0 || vc->waveKey != p->waveKey || vc->pitchKey != p->pitchKey;
    if (keyChanged) {
        vc->waveKey = p->waveKey;
        vc->pitchKey = p->pitchKey;
    }
    vc->smoothMode = p->init != 0 ? 0 : p->levelSmoothing;

    for (i = 0; i < 3; i++) {
        const sq80_oscp_t *op = &p->osc[i];
        sq80_osc_t *o = &vc->osc[i];
        /* osc 0 keeps running (silently) when it is the sync or AM source of an enabled osc 1 */
        int source = i == 0 && p->osc[1].enabled != 0 && (p->sync != 0 || p->amMode != 0);
        int recalc, oneShot, amSel = 0;
        int32_t pitch, mode, noPhaseCopy, mp;
        uint8_t page = 0, waveReg = 0;
        float amp;
        if (op->enabled == 0 && !source) {
            o->enabled = 0;
            o->valid = 0;
            o->semitone = 0;
            o->fine = 0;
            o->pitch = 0;
            o->modPitch = 0;
            o->pitchMod = 0;
            o->level = 0;
            o->halted = -1;
            continue;
        }
        recalc = keyChanged || o->valid == 0 || op->wave != o->wave || op->semitone != o->semitone ||
                 op->fine != o->fine || (i == 1 && (p->sync != 0) != (o->mode == 2));
        if (recalc) {
            o->wave = op->wave;
            o->semitone = op->semitone;
            o->fine = op->fine;
            d_compute_pitch(vc->waveKey, vc->pitchKey, &pitch, &waveReg, &page, op->wave, op->fine, op->semitone);
        } else {
            pitch = o->pitch;
            /* the original reads an uninitialised stack byte here: osc 0's bank bit 0 at its last recalc */
            waveReg = (uint8_t)((vc->osc[0].bank & 1u) << 7);
        }
        noPhaseCopy = p->resetPhase;
        oneShot = (uint32_t)op->wave >= 0x36u;
        if (!recalc) {
            mode = o->mode;
        } else if (i != 1) {
            mode = oneShot ? 1 : 0;
            if (oneShot)
                noPhaseCopy = -1;
        } else if (p->sync != 0) {
            mode = 2;
        } else if (p->amMode == 1) {
            mode = 0;
            if (oneShot)
                noPhaseCopy = -1;
        } else {
            mode = oneShot ? 1 : 0;
            if (oneShot)
                noPhaseCopy = -1;
        }
        if (i == 0)
            osc0WaveReg = waveReg;
        else if (i == 1)
            amSel = p->amMode == 1;

        o->enabled = op->enabled;
        o->valid = -1;
        o->pitch = pitch;
        mp = d_add32(pitch, op->pitchMod);
        if (mp < 0)
            mp = 0;
        o->modPitch = mp;
        o->pitchMod = op->pitchMod;
        o->level = op->level;
        o->freq = d_pitch_to_freq(d_add32(mp, -16));
        if (noPhaseCopy != 0) {
            o->acc = 0;
            o->wrapped = 0;
        } else if (p->init != 0 && p->linkedSlot > 0) {
            const sq80_osc_t *src = &all[p->linkedSlot - 1].osc[i];
            o->acc = src->acc;
            o->wrapped = src->wrapped;
        }
        o->halted = 0;
        if (recalc) {
            uint8_t bankBit0From, accBits;
            o->page = page;
            o->mode = mode;
            o->amBug = (amSel && p->amBug != 0) ? -1 : 0;
            bankBit0From = o->amBug != 0 ? osc0WaveReg : waveReg;   /* SQ-80 AM bug */
            o->bank = ((waveReg & 0x40u) >> 5) | (uint32_t)(bankBit0From >> 7);
            o->sizeLog2 = ((waveReg >> 3) & 7) + 8;
            o->resolution = waveReg & 7;
            o->address = (o->bank << 16) + (o->page << 8);
            accBits = (uint8_t)(o->resolution + 0x11);
            o->accMask = (1u << (accBits & 31u)) - 1u;
            o->shift = (int32_t)accBits - o->sizeLog2;
            o->tbl = sq80_rom_region(o->address, o->sizeLog2);
        }
        amp = d_level_to_amp(op->level);
        if (p->init != 0) {
            d_set_amp_target(vc, i, amp);
            o->levelCur = amp;
            o->levelPrev = amp;
        } else if (vc->smoothMode == 1) {              /* EMU: one control step behind */
            d_set_amp_target(vc, i, o->levelCur);
            o->levelPrev = o->levelCur;
            o->levelCur = amp;
        } else if (vc->smoothMode == 2) {              /* FAST */
            d_set_amp_target(vc, i, amp);
            o->levelPrev = o->levelCur;
            o->levelCur = amp;
        } else {
            d_set_amp_target(vc, i, amp);
        }
    }
    for (i = 0; i < 3; i++) {                          /* resampler order from the fastest table step rate */
        const sq80_osc_t *o = &vc->osc[i];
        uint8_t sh;
        uint32_t rate;
        if (o->enabled == 0)
            continue;
        sh = (uint8_t)((uint8_t)o->sizeLog2 - 1u - (uint8_t)o->resolution);
        rate = o->freq << (sh & 31u);
        if (maxRate < rate)
            maxRate = rate;
    }
    order = 4;
    for (j = 0; j < 3; j++)
        if ((float)maxRate < D_INTERP_THR[j]) {
            order = j + 1;
            break;
        }
    vc->interpOrder = order;
    p->init = 0;
    p->resetPhase = 0;
    p->newNote = 0;
    p->forceRecalc = 0;
}

SQ80_FN void sq80_doc_interpolate_levels(sq80_docv_t *vc)    /* FUN_0045c378 */
{
    int i;
    if (vc->smoothMode <= 0)
        return;
    for (i = 0; i < 3; i++) {
        const sq80_osc_t *o = &vc->osc[i];
        if (o->valid == 0)
            continue;
        if (vc->smoothMode == 1) {                     /* EMU: halfway */
            d_set_amp_target(vc, i, (o->levelCur + o->levelPrev) * 0.5f);
        } else if (vc->smoothMode == 2) {              /* FAST: half a step ahead, 0..1 */
            float x = (3.0f * o->levelCur - o->levelPrev) * 0.5f;
            if (!(x >= 0.0f))
                x = 0.0f;
            else if (x > 1.0f)
                x = 1.0f;
            d_set_amp_target(vc, i, x);
        }
    }
}

SQ80_FN static inline int32_t d_step(sq80_docv_t *vc, int osc)   /* one DOC step (inlined in FUN_0045c7f4) */
{
    sq80_osc_t *o = &vc->osc[osc];
    uint32_t b, a;
    if (o->halted != 0)
        return 0;
    b = o->tbl ? o->tbl[o->acc >> (o->shift & 31)] : 0u;
    if (b == 0) {                                      /* a zero sample halts the oscillator */
        o->halted = 1;
        return 0;
    }
    if (o->wrapped != 0) {
        o->wrapped = 0;
        if (osc == 0 && vc->osc[1].mode == 2)
            vc->osc[1].acc = 0;                        /* hard sync */
        o->halted = o->mode == 1 ? 1 : 0;              /* a one-shot ends after one pass */
    }
    a = o->acc + o->freq;
    if (a >= o->accMask) {
        a &= o->accMask;
        o->wrapped = 1;
    }
    o->acc = a;
    return (int32_t)b - 128;
}

/* FUN_0045c7f4 over n samples into buf (FM-1: a block at a time). The same arithmetic, sample for sample, as SQ8L's one
 * sample a call; the resampler's history, coefficients and phase and the DC blocker's state stay in locals for the block
 * (one sample a call reloaded and stored them all through the pointer each time: half the voice's cost on the FM-1) */
SQ80_FN void sq80_doc_render_block(sq80_docv_t *vc, float *buf, uint32_t n)
{
    uint32_t i, phase = vc->phase, prev = vc->prevPhase;
    int32_t order = vc->interpOrder, dith = vc->ditherIndex, dcb = vc->dcBlock;
    float h0 = vc->hist[0], h1 = vc->hist[1], h2 = vc->hist[2], h3 = vc->hist[3];
    float c0 = vc->coef[0], c1 = vc->coef[1], c2 = vc->coef[2], c3 = vc->coef[3];
    float dx1 = vc->dcX1, dx2 = vc->dcX2, dy1 = vc->dcY1, dy2 = vc->dcY2;
    sq80_osc_t *o = vc->osc;
    for (i = 0; i < n; i++) {
        float t, out, tp;
        if (phase <= prev) {                           /* the resampler wrapped: the next DOC sample */
            int32_t s0 = d_step(vc, 0), s1 = d_step(vc, 1), s2 = d_step(vc, 2);
            float sum;
            if (vc->amMode == 0) {
                float t0 = o[0].enabled != 0 ? (float)s0 * D_SAMPLESCALE * o[0].amp : 0.0f;
                sum = t0 + (float)s1 * D_SAMPLESCALE * o[1].amp;
                sum = sum + (float)s2 * D_SAMPLESCALE * o[2].amp;
                o[0].amp = D_SMOOTH_POLE * o[0].amp + o[0].ampTarget;
                o[1].amp = D_SMOOTH_POLE * o[1].amp + o[1].ampTarget;
                o[2].amp = D_SMOOTH_POLE * o[2].amp + o[2].ampTarget;
            } else {                                   /* AM: osc 0 silent, its sample drives osc 1's level */
                sum = (float)s1 * D_SAMPLESCALE * o[1].amp + (float)s2 * D_SAMPLESCALE * o[2].amp;
                o[1].amp = ((float)s0 * D_AMSCALE + D_AMOFFSET) * D_AMSMOOTH_GAIN + D_AMSMOOTH_POLE * o[1].amp;
                o[2].amp = D_SMOOTH_POLE * o[2].amp + o[2].ampTarget;
            }
            h0 = h1;
            h1 = h2;
            h2 = h3;
            h3 = sum + ((dith & 1) ? -D_DITHER : D_DITHER);
            dith = (dith + 1) & 1;
            switch (order) {                           /* the polynomial through the history */
            case 0:
                break;
            case 1:
                c0 = h1 - h0;
                break;
            case 2:
                c0 = h1 * 2.0f - (h0 * 1.5f + h2 * 0.5f);
                c1 = (h0 + h2) * 0.5f - h1;
                break;
            case 3: {
                float slope = c0 + c1 * 2.0f + c2 * 3.0f;
                float n1 = h1 * 2.0f - (h0 * 1.75f + h2 * 0.25f);
                float n2 = (h0 * 0.75f + h2 * 0.25f) - h1;
                c0 = slope;
                if (!(d_fabs(slope) >= D_JUMP)) {
                    c1 = n1;
                    c2 = n2;
                } else {
                    c1 = n1 - c0 * 1.5f;
                    c2 = n2 + c0 * 0.5f;
                }
                break;
            }
            default: {
                float slope = c0 + c1 * 2.0f + c2 * 3.0f + c3 * 4.0f;
                float n1 = (h1 * 3.0f - (h0 * K85_36 + h2 * 0.75f)) + h3 * K1_9;
                float n2 = ((h0 * K5_3 + h2) - h1 * 2.5f) - h3 * K1_6;
                float n3 = (h1 * 0.5f - (h0 * K11_36 + h2 * 0.25f)) + h3 * K1_18;
                c0 = slope;
                if (!(d_fabs(slope) >= D_JUMP)) {
                    c1 = n1;
                    c2 = n2;
                    c3 = n3;
                } else {
                    float sl = c0;
                    c1 = n1 - sl * K11_6;
                    c2 = n2 + sl;
                    c3 = n3 - sl * K1_6;
                }
                break;
            }
            }
        }
        t = (float)(int32_t)phase * D_PHASESCALE;      /* evaluate at the resampler phase, t in [0, 1) */
        out = h0;
        tp = t;
        if (order > 0) {                               /* (SQ8L's loop over the coefficients, unrolled) */
            out = out + c0 * tp;
            tp = tp * t;
            if (order > 1) {
                out = out + c1 * tp;
                tp = tp * t;
                if (order > 2) {
                    out = out + c2 * tp;
                    tp = tp * t;
                    if (order > 3)
                        out = out + c3 * tp;
                }
            }
        }
        prev = phase;
        phase = (phase + D_PHASEINC) & D_PHASEMASK;
        if (dcb != 0) {
            /* SQ8L sums b0 x + b1 x1 + b2 x2 - a1 y1 - a2 y2 in double; in single the 15 Hz poles (a1 ~ -1.999,
             * a2 ~ 0.996) cancel away the low digits (60 dB of error). The same filter in a form single keeps:
             * b1 = -2 b0 and b2 = b0 exactly, so the input part is b0 times the second difference; the feedback
             * is y1 + (y1 - y2) plus the two small exact remainders (-a1 - 2) y1 + (1 - a2) y2. (Against SQ8L the
             * output still wanders below 20 Hz: SQ8L adds the new sample in double to a history stored in single,
             * and the 15 Hz poles lift that rounding by ~96 dB; here input and history are the same single.) */
            float y = D_DCB0 * ((out - dx1) - (dx1 - dx2));
            y = y + (dy1 + (dy1 - dy2) + (D_DCC1 * dy1 + D_DCC2 * dy2));
            dx2 = dx1;
            dy2 = dy1;
            dx1 = out;
            dy1 = y;
            out = y;
        }
        buf[i] = out;
    }
    vc->phase = phase;
    vc->prevPhase = prev;
    vc->ditherIndex = dith;
    vc->hist[0] = h0, vc->hist[1] = h1, vc->hist[2] = h2, vc->hist[3] = h3;
    vc->coef[0] = c0, vc->coef[1] = c1, vc->coef[2] = c2, vc->coef[3] = c3;
    vc->dcX1 = dx1, vc->dcX2 = dx2, vc->dcY1 = dy1, vc->dcY2 = dy2;
}
SQ80_FN float sq80_doc_render(sq80_docv_t *vc)        /* one sample (SQ8L's call) */
{
    float y;
    sq80_doc_render_block(vc, &y, 1);
    return y;
}

/* (Magitrac build) SQ-80 engine: one voice. Ported from sq8l-revival src/engine/Master.cpp (SQ8L 0.91b by
 * Siegfried Kullmann; no licence, see PROVENANCE.md). Comments name the original's functions. */
#include "sq80_voice.h"
#include "sq80_tables.h"
#include "sq80_derived.h"

#define MUL(a, b) ((int32_t)((uint32_t)(a) * (uint32_t)(b)))
#define S8(b) ((int32_t)(int8_t)(b))
#define SQ80_VOLUME 0.8f                 /* the master's volume */

SQ80_FN static inline int32_t word16(const uint8_t *p) { return (int16_t)(p[0] | p[1] << 8); }
SQ80_FN static inline int32_t clamp_key(int32_t k) { return k > 0 ? (k < 0x7f ? k : 0x7f) : 0; }

SQ80_FN void sq80_ctl_reset(sq80_ctl_t *c)
{
    uint32_t i;
    for (i = 0; i < 0x82; i++)
        c->ctrl[i] = 0;
    c->ctrl[7] = 0x7f;
    c->ctrl[8] = 0x40;
    c->ctrl[74] = 0x40;
    c->ctrl[75] = 0x40;
}

SQ80_FN void sq80_voice_reset(sq80_voice_t *v)
{
    uint8_t *b = (uint8_t *)v;
    uint32_t i;
    for (i = 0; i < sizeof *v; i++)
        b[i] = 0;
    v->key = -1;
    sq80_doc_reset(&v->dv, &v->dp);
    sq80_filt_init(&v->flt);
    sq80_amp_init(&v->amp);
    for (i = 0; i < 4; i++) {
        sq80_lfo_init(&v->lfo[i]);
        sq80_env_reset(&v->env[i]);
    }
}

/* modulation source src (-1..0x91): FUN_00463808 */
SQ80_FN static int32_t mod_source(const sq80_voice_t *v, const sq80_ctl_t *c, int32_t src)
{
    int32_t n;
    if (src < 0 || src > 0x91)
        return 0;
    if (src < 16)
        return v->mod[src];
    if (src == 0x81)                     /* (sic: CC 113 reads 0) */
        return 0;
    n = src - 16;
    if (n == 0x81)
        return v->bendActive ? c->ctrl[0x81] : 0;
    return c->ctrl[n];
}

SQ80_FN static void key_scaling(sq80_voice_t *v, int32_t key)   /* FUN_00462da4 */
{
    v->mod[10] = key;
    v->mod[11] = key <= 0x20 ? -0x80 : (key >= 0x5f ? 0x7c : (key - 0x40) * 4);
}

SQ80_FN static void lfo_static(sq80_lfo_t *l, const uint8_t *blk)   /* the LfoParams fields set at the start too */
{
    l->freqIn = (blk[0] & 0x7f) << 8;
    l->humanIn = S8(blk[2]);
    l->waveIn = S8(blk[3]);
    l->level1In = S8(blk[4]);
    l->delayIn = blk[5] & 0x3f;
    l->level2In = S8(blk[6]);
    l->delayModeIn = (blk[5] >> 6) & 1;
    l->reverseIn = (blk[0xd] >> 4) & 1;
    l->oneShotIn = (blk[0xd] >> 5) & 1;
}

SQ80_FN static void voice_begin(sq80_voice_t *v, int32_t key, int32_t vel)   /* startVoice's common tail */
{
    uint32_t i;
    for (i = 0; i < 16; i++)
        v->mod[i] = 0;
    v->mod[8] = SQ80_VelocityCurve1[clamp_key(vel)];
    v->mod[9] = SQ80_VelocityCurve2[clamp_key(vel)];
    key_scaling(v, key);
}

/* FUN_004625d4 (newNote, fullInit; stolen from itself). legatoSteal: from where the voice is (its envelopes from
 * their levels unless envRestart, the amp and filter on); oscRestart: the waves from their starts; fadeIn: the voice
 * from silence over the program's fade (SQ8L: whenever legatoSteal) */
SQ80_FN static void start_as(sq80_voice_t *v, const uint8_t *prog, uint32_t progId, int32_t key, int32_t vel, int legatoSteal,
                     int envRestart, int oscRestart, int fadeIn)
{
    int32_t t, i, sounding = v->active && !v->finished;
    v->prog = prog;
    v->progId = progId;
    v->fading = 0;
    v->fadeRemaining = 0;
    v->fadeGain = 1.0f;
    v->fadeStep = 0.0f;
    t = S8(prog[0x9b]);
    if (t > 3)
        t = 3;
    v->fadeInLength = t >= 0 ? SQ80_FadeIn[t].n : 0;
    v->fadeInStep = t >= 0 ? SQ80_FadeIn[t].step : 0.0f;
    if (fadeIn) {
        v->fadeRemaining = v->fadeInLength;
        if (v->fadeInLength > 0) {
            v->fading = -1;
            v->fadeStep = v->fadeInStep;
            v->fadeGain = 0.0f;
        }
    }
    v->released = 0;
    v->finished = 0;
    v->ctrlCountdown = 0;
    v->muffle = (prog[0x13b] >> 2) & 1;
    if (!sounding)                       /* (restarted while sounding: the filter runs on, as SQ8L's on the mix) */
        v->mx1 = v->mx2 = v->my1 = v->my2 = 0.0f;
    v->tickParity = 0;
    for (i = 0; i < 4; i++) {            /* the LFOs (the note's phase offset is 0) */
        const uint8_t *blk = prog + 0xa2 + i * 0x10;
        int32_t phase = S8(blk[1]);
        int reset = phase >= 0;
        lfo_static(&v->lfo[i], blk);
        v->lfo[i].smoothIn = (blk[0xf] & 0x3f) << 2;
        sq80_lfo_trigger(&v->lfo[i], reset ? phase : 0, reset);
    }
    for (i = 0; i < 4; i++) {            /* the envelopes */
        const uint8_t *e = prog + 0x6a + i * 0xe;
        int cycle = S8(prog[0x177]) > 0 || (e[0xc] & 1);
        if (!legatoSteal)
            sq80_env_start(&v->env[i], e, key, vel, 1, cycle, 0);
        else
            sq80_env_start(&v->env[i], e, key, vel, envRestart, cycle, &v->env[i]);
    }
    sq80_filt_set_key(&v->flt, S8(prog[0x13c]) - 1);
    sq80_amp_set_saturation(&v->amp, S8(prog[0x13a]));
    v->tickCount = 0;
    if (!legatoSteal) {
        sq80_filt_copy(&v->flt, 0);
        sq80_amp_start(&v->amp, 0);
    } else {
        sq80_amp_start(&v->amp, &v->amp);   /* (from itself: SQ8L's step copy quirk included) */
    }
    v->dca4Mode = (prog[0x196] >> 1) & 1;
    i = prog[0x9b];
    if (i > 3)
        i = 3;
    v->amp.rampLength = SQ80_AmpRamp[v->dca4Mode * 4 + i].n;
    v->amp.rampStep = SQ80_AmpRamp[v->dca4Mode * 4 + i].step;
    voice_begin(v, key, vel);
    sq80_doc_start(&v->dp, key, 0, -1, oscRestart ? -1 : 0);   /* linked to itself (all = &v->dv) */
    v->key = key;
    v->active = -1;
}

SQ80_FN void sq80_voice_start(sq80_voice_t *v, const uint8_t *prog, uint32_t progId, int32_t key, int32_t vel,
                      const sq80_ctl_t *c)
{
    int legatoSteal;
    (void)c;
    key = clamp_key(key);
    legatoSteal = S8(prog[0x174]) > 0 && v->progId == progId && v->prog && v->key == key;   /* VC: the same voice */
    start_as(v, prog, progId, key, vel, legatoSteal, S8(prog[0x175]) > 0, S8(prog[0x176]) > 0, legatoSteal);
}

/* (not in SQ8L: the host's retrigger of a sounding voice, its key again with VC off) as a new voice taking the key
 * while the old one rings on sounds: the envelopes run their attack again from their levels, the waves, amp and
 * filter go on; no fade (nothing jumps) */
SQ80_FN void sq80_voice_continue(sq80_voice_t *v, const uint8_t *prog, uint32_t progId, int32_t key, int32_t vel)
{
    start_as(v, prog, progId, clamp_key(key), vel, 1, 0, 0, 0);
}

SQ80_FN void sq80_voice_legato(sq80_voice_t *v, int32_t key, int32_t vel)   /* startVoice (no newNote, no fullInit) */
{
    key = clamp_key(key);
    v->fading = 0;
    v->fadeRemaining = 0;
    v->fadeGain = 1.0f;
    v->fadeStep = 0.0f;
    v->released = 0;
    v->ctrlCountdown = 0;                /* (the control clock starts again, as for a new note) */
    v->tickParity = 0;
    v->tickCount = -1;
    voice_begin(v, key, vel);
    sq80_doc_start(&v->dp, key, -1, 0, 0);
    v->key = key;
}

SQ80_FN void sq80_voice_retarget(sq80_voice_t *v, int32_t key)   /* Master::retarget, no glide (the host's) */
{
    key = clamp_key(key);
    sq80_doc_set_keys(&v->dv, &v->dp, &v->dv, key, 0);
    v->key = key;
    key_scaling(v, key);
}

SQ80_FN void sq80_voice_release(sq80_voice_t *v, const sq80_ctl_t *c)   /* FUN_00462de4 */
{
    int i, pedal = (uint8_t)c->ctrl[64] != 0;
    if (!v->active || v->released)
        return;
    for (i = 0; i < 4; i++)
        sq80_env_release(&v->env[i], pedal);
    v->released = -1;
}

/* SQ8L's Round(1/127 * vol * lvl) under round toward zero: its 80-bit 1/127 is a hair under, so an exact
 * multiple comes out one less (CC7 at 127: the level one under the envelope's) */
SQ80_FN static int32_t vol_level(int32_t vol, int32_t lvl)
{
    int32_t p = vol * lvl, q = p / 127;
    if (p != 0 && p % 127 == 0)
        q -= p > 0 ? 1 : -1;
    return q;
}

SQ80_FN static void control_update(sq80_voice_t *v, const sq80_ctl_t *c)   /* FUN_00463890 */
{
    const uint8_t *prog = v->prog, *P = prog + 0x22, *F, *A;
    int32_t pitch, mode, i, fmod, levelMod, panMod, lvl, vol, dcb, pedal = (uint8_t)c->ctrl[64] != 0;
    if (v->tickParity != 0) {            /* the odd updates: only the DOC's level steps */
        sq80_doc_interpolate_levels(&v->dv);
        v->tickParity = v->tickParity < 1 ? v->tickParity + 1 : 0;
        return;
    }
    v->tickParity = 1;
    v->mod[12] = 0;                      /* (poly pressure: none) */
    pitch = v->pitch;                    /* the host's glide, bend, LFO, tune */
    mode = S8(P[0x16f]);                 /* bend mode: pitch bend as a modulation source while... */
    if (mode >= 4)
        mode -= 3;
    v->bendActive = (mode == 1 || mode == 3) ? !v->released : 1;
    for (i = 0; i < 4; i++)
        v->mod[4 + i] = sq80_env_tick(&v->env[i], pedal);

    for (i = 0; i < 4; i++) {            /* the LFOs */
        const uint8_t *blk = P + 0x80 + i * 0x10;
        sq80_lfo_t *L = &v->lfo[i];
        int32_t level = 0, val, m;
        lfo_static(L, blk);
        L->smoothIn = 0;
        L->amIn = 0;
        val = mod_source(v, c, word16(blk + 0xa));
        m = (blk[0xd] >> 2) & 3;
        if (m < 2) {
            if (val > 0 || m > 0)
                L->freqIn += MUL(S8(blk[0xc]), val) * 2;
        } else if (m == 2) {
            level = MUL(S8(blk[0xc]), val) * 4;
        } else {
            L->smoothIn = MUL(S8(blk[0xc]), val);
        }
        val = mod_source(v, c, word16(blk + 7));
        m = blk[0xd] & 3;
        if (m < 2) {
            if (val > 0 || m > 0)
                L->amIn += MUL(S8(blk[9]), val) / 0x3f;
        } else if (m == 2) {
            level += MUL(S8(blk[9]), val) * 8;
        } else {
            L->smoothIn = MUL(S8(blk[9]), val) * 2;
        }
        level += (blk[0xe] & 0x3f) << 10;
        if (!(blk[0xe] & 0x40)) {
            L->phaseIn = level;
            L->twinIn = 0;
        } else {
            L->phaseIn = 0;
            L->twinPhaseIn = level;
            L->twinIn = 1;
        }
        if (L->smoothIn == 0)
            L->smoothIn = (blk[0xf] & 0x3f) << 2;
        else
            L->smoothIn = (((blk[0xf] & 0x3f) << 8) + L->smoothIn) / 64;
        v->mod[i] = sq80_lfo_tick(L);
    }

    for (i = 0; i < 3; i++) {            /* MAT1-3: (s1 a1 + s2 a2 + s3 a3) ((s4 - 127) a4 + 8001) / 504063 */
        const uint8_t *M = P + 0xc0 + i * 0xc;
        int32_t sum = MUL(mod_source(v, c, word16(M)), S8(M[2]));
        int32_t scale;
        sum += MUL(mod_source(v, c, word16(M + 3)), S8(M[5]));
        sum += MUL(mod_source(v, c, word16(M + 6)), S8(M[8]));
        scale = MUL(mod_source(v, c, word16(M + 9)) - 0x7f, S8(M[0xb])) + 0x1f41;
        v->mod[13 + i] = (sum != 0 || scale != 0) ? MUL(sum, scale) / 0x7b0ff : 0;
    }

    v->dp.amMode = S8(P[0x14f]);         /* the oscillators */
    v->dp.sync = S8(P[0x14e]) > 0 ? -1 : 0;
    v->dp.amBug = (P[0x170] & 1) ? -1 : 0;
    v->dp.levelSmoothing = ((P[0x170] >> 1) & 3) + 1;
    dcb = (P[0x170] >> 3) & 3;
    v->dp.dcBlock = dcb == 0 ? (S8(P[0x14e]) > 0 ? 1 : 0) : (dcb == 1 ? 1 : 0);
    for (i = 0; i < 3; i++) {
        const uint8_t *S = P + i * 0x18;
        sq80_oscp_t *O = &v->dp.osc[i];
        int32_t fm = MUL(mod_source(v, c, word16(S + 5)), S8(S[7]));
        int32_t am = MUL(mod_source(v, c, word16(S + 0x10)), S8(S[0x12]));
        fm += MUL(mod_source(v, c, word16(S + 8)), S8(S[0xa]));
        am += MUL(mod_source(v, c, word16(S + 0x13)), S8(S[0x15]));
        O->enabled = S8(S[0xf]) > 0 ? -1 : 0;
        O->wave = word16(S + 3);
        O->semitone = S8(S[0]) * 12 + S8(S[1]);
        O->fine = S8(S[2]);
        O->pitchMod = pitch + fm;
        O->level = am * 4 + (S8(S[0xe]) << 9);
    }
    sq80_doc_update(&v->dv, &v->dp, &v->dv);

    /* the filter: FREQ * 2 + (mods + key tracking + (CC74 - 64) * 192) / 64 */
    sq80_filt_set_key(&v->flt, S8(prog[0x13c]) - 1);
    F = P + 0xe4;
    fmod = MUL(mod_source(v, c, word16(F + 4)), S8(F[6]));
    fmod += MUL(mod_source(v, c, word16(F + 7)), S8(F[9]));
    fmod += MUL(v->key, S8(F[2])) * 2;
    fmod += (mod_source(v, c, 0x5a) - 0x40) * 64 * 3;
    sq80_filt_set(&v->flt, S8(F[0]) * 2 + fmod / 64, S8(F[1]), v->tickCount == 0);

    /* the amp (DCA4) */
    sq80_amp_set_saturation(&v->amp, S8(P[0x118]));
    A = P + 0x110;
    levelMod = MUL(mod_source(v, c, word16(A + 2)), S8(A[4]));
    panMod = MUL(mod_source(v, c, word16(A + 5)), S8(A[7]));
    panMod += mod_source(v, c, 0x18) - 0x40;                       /* CC8 */
    lvl = S8(A[0]) * 1032;                                         /* Round(0.01638 * level * 63), the note level */
    lvl = lvl / 1000 - (lvl != 0 && lvl % 1000 == 0 ? (lvl > 0 ? 1 : -1) : 0);
    lvl += (int32_t)((uint32_t)mod_source(v, c, 0x1b) >> 1);       /* CC11 */
    lvl = MUL(lvl, MUL(sq80_env_shaped(&v->env[3]), 2));
    lvl /= 64;
    vol = mod_source(v, c, 0x17) + levelMod / 64;                  /* CC7 */
    sq80_amp_set_smoothing(&v->amp, SQ80_AmpSmoothing[v->dca4Mode]);
    sq80_amp_set_level_pan(&v->amp, vol_level(vol, lvl), S8(prog[0x133]) + panMod / 128, 1.0f, 0);
    if (v->tickCount == 1) {
        v->amp.rampLength = SQ80_AmpRamp[v->dca4Mode * 4 + 3].n;
        v->amp.rampStep = SQ80_AmpRamp[v->dca4Mode * 4 + 3].step;
    }
    if (v->tickCount >= 0 && v->tickCount < 0x7fffffff)
        v->tickCount++;
}

#ifdef SQ_PROF                           /* (FM-1 profile build, eng_sq80.c) TIMER4 between the stages */
#define SQP_LAP(sum) do { pt1 = fm1_ticks(); sum += pt1 - pt0; pt0 = pt1; } while (0)
#define SQP_FLUSH(k) do { dp_sq_ctrl += pc; dp_sq_doc += pd; dp_sq_filt += pf; dp_sq_rest += pr; dp_sq_smp += (k); } while (0)
#else
#define SQP_LAP(sum) do { } while (0)
#define SQP_FLUSH(k) do { } while (0)
#endif
#define SQ80_SEG 32u                     /* the longest run rendered a stage at a time */

/* the amp (sq80_amp_process), the fades, the mono sum, the muffle and the volume over n samples of x, added to out, the
 * state in locals. Mono: SQ8L's (x volL + x volR) / 2 times the volume as one gain, x (volL + volR) / 2 * volume, worked
 * out again only while the level ramps (the muffle is linear: the volume before it is the same); against one sample a
 * call through the stereo amp it differs in the last bit (the rounding), sample for sample */
SQ80_FN static void amp_block(sq80_voice_t *v, const float *x, float *out, uint32_t n)
{
    sq80_amp_t *a = &v->amp;
    float volL = a->volL, volR = a->volR, stepL = a->stepL, stepR = a->stepR;
    float thr = a->satThreshold, cub = a->satCubic, lin = a->satLinear;
    float fadeGain = v->fadeGain, fadeStep = v->fadeStep;
    float mx1 = v->mx1, mx2 = v->mx2, my1 = v->my1, my2 = v->my2;
    int32_t ramp = a->rampCount, fadeRem = v->fadeRemaining, fading = v->fading, sat = a->satIndex >= 0, muf = v->muffle;
    float gm = (volL + volR) * (0.5f * SQ80_VOLUME);
    uint32_t i;
    for (i = 0; i < n; i++) {
        float y = x[i];
        if (sat) {
            float ax = y < 0.0f ? -y : y;
            if (!(thr >= ax))
                y = y >= 0.0f ? 1.0f : -1.0f;
            else
                y = (ax * ax * cub + lin) * y;
        }
        y = y * (fading ? fadeGain : 1.0f) * gm;
        if (ramp > 0) {
            volL = volL + stepL;
            volR = volR + stepR;
            gm = (volL + volR) * (0.5f * SQ80_VOLUME);
        }
        ramp = (int32_t)((uint32_t)ramp - 1u);
        if (fading) {
            if (fadeRem > 0) {
                fadeRem--;
                fadeGain = fadeGain + fadeStep;
            } else {
                fading = 0;
            }
        }
        if (muf) {                       /* FUN_004643e0 */
            float z = SQ80_MUF_B1 * mx1 + SQ80_MUF_B2 * mx2 - SQ80_MUF_A1 * my1 - SQ80_MUF_A2 * my2 + SQ80_MUF_B0 * y;
            mx2 = mx1;
            mx1 = y;
            my2 = my1;
            my1 = z;
            y = z;
        }
        out[i] += y;
    }
    a->volL = volL, a->volR = volR, a->rampCount = ramp;
    v->fadeGain = fadeGain, v->fadeRemaining = fadeRem, v->fading = fading;
    v->mx1 = mx1, v->mx2 = mx2, v->my1 = my1, v->my2 = my2;
}

/* FUN_00464410, a stage at a time over the runs between two control updates (SQ8L does each sample through all of
 * them): a run starts at a sample whose control step ran (an update or not) and takes the samples after it up to the
 * next update; the release tail's end (SQ8L tests it each sample) is where the run is cut. Sample for sample the same */
SQ80_FN void sq80_voice_render(sq80_voice_t *v, const sq80_ctl_t *c, float *out, uint32_t n)
{
    float buf[SQ80_SEG];
    uint32_t i = 0, m;
#ifdef SQ_PROF
    uint32_t pt0 = fm1_ticks(), pt1, pc = 0, pd = 0, pf = 0, pr = 0;
#endif
    while (i < n) {
        int32_t cd;
        if (v->ctrlCountdown <= 0) {     /* this sample's control step */
            v->ctrlCountdown += SQ80_CTRL_STEP;
            if (v->env[3].active)
                control_update(v, c);
            if (!v->env[3].active)
                sq80_doc_stop(&v->dv);
        } else {
            v->ctrlCountdown -= 0x400;
        }
        for (m = 1, cd = v->ctrlCountdown; i + m < n && m < SQ80_SEG && cd > 0; m++)
            cd -= 0x400;                 /* (the samples after it with no update: their steps) */
        v->ctrlCountdown = cd;
        if (!v->env[3].active) {         /* the tail: samples left while the amp's count is above -RELEASE */
            int64_t left = (int64_t)v->amp.rampCount + SQ80_DOC_RELEASE;
            if (left < (int64_t)m) {
                m = left > 0 ? (uint32_t)left : 0u;
                v->finished = 1;
            }
        }
        SQP_LAP(pc);
        if (m) {
            sq80_doc_render_block(&v->dv, buf, m);
            SQP_LAP(pd);
            sq80_filt_block(&v->flt, buf, m);
            SQP_LAP(pf);
            amp_block(v, buf, out + i, m);
            SQP_LAP(pr);
        }
        i += m;
        if (v->finished)
            break;
    }
    SQP_FLUSH(i);
}

/* (not in SQ8L: for the host's wave cache) every ROM region a voice of this program can read, at any key: its
 * oscillators' waves in each key zone (osc 1's AM-bug bank too) and its LFOs' ROM waves. Merged into ranges
 * [r[i][0], r[i][1]), in address order; returns how many (at most max; more are dropped) */
SQ80_FN static void reg_add(uint32_t (*r)[2], int *n, int max, uint32_t a, uint32_t e)
{
    int i;
    for (i = 0; i < *n; i++)
        if (a >= r[i][0] && e <= r[i][1])
            return;                      /* (had it) */
    if (*n < max) {
        r[*n][0] = a;
        r[*n][1] = e;
        (*n)++;
    }
}

SQ80_FN int sq80_prog_regions(const uint8_t *prog, uint32_t (*r)[2], int max)
{
    const uint8_t *P = prog + 0x22;
    int32_t amMode = S8(P[0x14f]), sync = S8(P[0x14e]) > 0, en1 = S8(P[0x18 + 0xf]) > 0 || amMode == 1;
    int n = 0, i, k, j;
    uint8_t wr0[128];
    for (i = 0; i < 3; i++) {
        const uint8_t *S = P + i * 0x18;
        int32_t wave = word16(S + 3), semi = S8(S[0]) * 12 + S8(S[1]), sz;
        int on = S8(S[0xf]) > 0 || (i < 2 && amMode == 1) || (i == 0 && en1 && (sync || amMode != 0));
        uint32_t a;
        uint8_t wr;
        if (!on)
            continue;
        for (k = 0; k < 128; k++) {
            sq80_doc_region(k, wave, semi, &a, &sz, &wr);
            if (i == 0)
                wr0[k] = wr;
            reg_add(r, &n, max, a, a + (1u << sz));
            if (i == 1 && amMode == 1 && (P[0x170] & 1)) {   /* the AM bug: bank bit 0 from osc 0's register */
                a = (a & ~0x10000u) | (uint32_t)(wr0[k] >> 7) << 16;
                reg_add(r, &n, max, a, a + (1u << sz));
            }
        }
    }
    for (i = 0; i < 4; i++) {            /* the LFOs' ROM waves (sq80_lfo.c) */
        int32_t w = S8(prog[0xa2 + i * 0x10 + 3]) - 5;
        if (w >= 0 && w <= 0x45) {
            const uint8_t *q = SQ80_LfoWaveParams + 4 * w;
            uint32_t kk = q[1] > 127 ? 127u : q[1], page = 0, wr = 0, a;
            if (q[0] < 75u) {
                const uint8_t *rec = SQ80_WaveSampleRecords + 4 * SQ80_WaveKeyMap[(uint32_t)q[0] * 16 + (kk >> 3)];
                page = rec[0];
                wr = rec[1];
            }
            a = ((((wr & 0x40u) >> 5) | (wr >> 7)) << 16 | page << 8) & 0x3ffffu;
            reg_add(r, &n, max, a, a + (1u << (((wr >> 3) & 7) + 8)));
        }
    }
    for (i = 1; i < n; i++)              /* in address order */
        for (j = i; j > 0 && r[j][0] < r[j - 1][0]; j--) {
            uint32_t t0 = r[j][0], t1 = r[j][1];
            r[j][0] = r[j - 1][0];
            r[j][1] = r[j - 1][1];
            r[j - 1][0] = t0;
            r[j - 1][1] = t1;
        }
    for (i = 0, j = 1; j < n; j++)       /* overlapping or touching: one range */
        if (r[j][0] <= r[i][1]) {
            if (r[j][1] > r[i][1])
                r[i][1] = r[j][1];
        } else {
            i++;
            r[i][0] = r[j][0];
            r[i][1] = r[j][1];
        }
    return n ? i + 1 : 0;
}

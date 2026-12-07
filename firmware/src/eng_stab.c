/* SPDX-License-Identifier: GPL-3.0-only */
/* STAB (Magitrac build): an organ chord stab as it comes off an old record. Measured off a classic
 * house organ stab: a drawbar organ (16' 5 1/3' 8': the chord's notes, their fifths, their octaves
 * below) whose partials never sit still, a band-limited body, and a steady hiss on top. Its dirt is not
 * distortion: every partial wanders in level (about +-3 dB) and in pitch (10..25 cents), on its own, at
 * an irregular rate; that smears each line into a band. Under it all a mono noise layer, 3..14 kHz.
 *
 * REG    the drawbar registration (WHEEL's 16: eng_drawbar.c DRW_REG)
 * TONE   the centre of the body: partials near it are kept, the ones far from it drop (to -20 dB)
 * BAND   how narrow that body is: 0 = flat (every partial as REG has it) .. 100 % = 8x per octave
 * WOBL   how far the partials wander, level and pitch together
 * RATE   how fast they wander (2..40 Hz, never periodic: each partial picks its own random times)
 * SPRD   a second copy of every partial, detuned up to 53 cents, wandering the other way
 * AIR    the noise layer's level (high-passed at ~3 kHz, 12 dB/octave, top softened at ~10 kHz); it sounds
 *        while the key is down and stops ~5 ms after it, whatever the release (the record's noise ends where
 *        the dry stab was cut: only the body rings on into the reverb, so the tail stays dark)
 * LOW    a 32' rank (two octaves under the note), 0..8 like a drawbar: the chord's shadow an octave
 *        under the 16' (the record has it, ~20 dB down)
 *
 * Cost: per sample and partial one table lookup and a multiply-add (two with SPRD), plus the noise
 * (a xorshift, three one-poles and a multiply); the wandering, the body and the levels run once per
 * block. State lives in the part's engine arena (engines.c eng_arena_of), as DRAWBAR's does. */
#define STB_NP (DRW_NP + 1u)    /* the nine bars and LOW (32', partial 9) */
#define STB_AIRK 11397          /* the air's high-pass: two one-poles (Q15) at ~3 kHz, the record's shelf starts there */
#define ENGI_STAB 12u                   /* ENGINES[] (engines.c): the SLICE slot, empty while FELUCCA_SLICE is 0 */

typedef struct {                 /* per part, once per block (stab_block) */
    int32_t g[STB_NP];           /* bar gains, Q15, normalised as DRAWBAR's */
    uint32_t lc;                 /* log2 of the body centre's phase increment, Q8 */
    int32_t band;                /* body sharpness, Q8 per octave (0 = flat) */
    int32_t wa, wf;              /* wander depth: level (Q15 of the gain), pitch (Q16 of the increment) */
    int32_t wn;                  /* mean glide length, blocks */
    int32_t sp;                  /* SPRD detune, Q16 of the increment */
    int32_t air;                 /* noise level (Q15) */
} stb_trk_t;

typedef struct {                 /* per voice */
    uint32_t ph[STB_NP], ph2[STB_NP];
    int32_t gp[STB_NP];          /* each partial's gain at the end of the last block (the ramp start) */
    int16_t av[STB_NP], ad[STB_NP];   /* level wander: value, its step per block (Q15) */
    int16_t fv[STB_NP], fd[STB_NP];   /* pitch wander: value, its step per block (Q15) */
    uint16_t an[STB_NP], fn[STB_NP];  /* blocks left to the next random target */
    int32_t rng, nz, h1, h2, lp;      /* wander dice, noise, its high-pass and low-pass states */
    uint8_t init;
    uint16_t ag;                      /* the air's gate (Q15): full while the key is down, gone ~5 ms after */
} stb_vc_t;

typedef struct { stb_trk_t t; stb_vc_t v[NVOICE]; } stb_part_t;
static stb_part_t *stb_of(const track_t *t) { return (stb_part_t *)eng_arena_of(t, ENGI_STAB); }

/* RATE -> mean glide length in blocks of CTL samples: a wander of 2 .. 40 Hz */
static const uint16_t STB_RATEN[128] = {
    345,336,329,321,314,306,299,292,285,279,272,266,260,254,248,242,236,231,225,220,215,210,205,200,196,191,187,182,
    178,174,170,166,162,158,154,151,147,144,141,137,134,131,128,125,122,119,116,114,111,108,106,103,101,99,96,94,92,
    90,88,86,84,82,80,78,76,74,73,71,69,68,66,65,63,62,60,59,57,56,55,53,52,51,50,49,48,46,45,44,43,42,41,40,39,38,
    38,37,36,35,34,33,33,32,31,30,30,29,28,28,27,26,26,25,25,24,23,23,22,22,21,21,20,20,19,19,18,18,18,17};

static inline uint32_t stb_log2q8(uint32_t x)        /* log2(x), Q8, mantissa linear (error < 0.09 octave) */
{
    uint32_t n;
    if (!x)
        return 0;
    n = 31u - (uint32_t)__builtin_clz(x);
    return (n << 8) | ((n >= 8u ? x >> (n - 8u) : x << (8u - n)) & 255u);
}

static void stab_block(track_t *t)
{
    stb_trk_t *T = &stb_of(t)->t;
    const int16_t *p = t->p;
    uint32_t k, fc;
    int32_t s = 0, lv[STB_NP];
    uint32_t norm;
    for (k = 0; k < STB_NP; k++) {
        lv[k] = DRW_LV[k < DRW_NP ? clamp(DRW_REG[(uint32_t)p[P_E0] & 15u][k] - '0', 0, 8) : clamp(p[P_E7], 0, 8)];
        s += lv[k];
    }
    norm = (uint32_t)(2u * 39322u * 32768u) / (uint32_t)(s + 49152);   /* as DRAWBAR: full bars don't stack up */
    for (k = 0; k < STB_NP; k++)
        T->g[k] = (int32_t)(((uint32_t)lv[k] * norm) >> 15);
    fc = CUTOFF_HZ[clamp(p[P_E1], 0, 127)];
    T->lc = stb_log2q8(fc * 97392u);                    /* the centre as a phase increment (2^32 / 44100 per Hz) */
    T->band = clamp(p[P_E2], 0, 127) * 16;              /* up to 8 per octave, Q8 */
    T->wa = clamp(p[P_E3], 0, 127) * 210;               /* level: up to +-0.81 of the gain */
    T->wf = clamp(p[P_E3], 0, 127) * 12;                /* pitch: up to +-2.3 % (+-40 cents) */
    T->wn = STB_RATEN[clamp(p[P_E4], 0, 127)];
    T->sp = clamp(p[P_E5], 0, 127) * 16;                /* up to 3.1 % (53 cents) */
    T->air = clamp(p[P_E6], 0, 127) * clamp(p[P_E6], 0, 127) / 2;   /* up to Q15 ~8000 (the noise is +-16384) */
}

static void stab_note_on(track_t *t, voice_t *v)
{
    uint32_t vi = (uint32_t)(v - t->v) % NVOICE, k;
    stb_vc_t *V = &stb_of(t)->v[vi];
    if (!V->init) {                                     /* spread phases, then free running (a stab starts mid-wave) */
        for (k = 0; k < STB_NP; k++) {
            V->ph[k] = (k * 0x9E3779B9u) ^ (vi * 0x7F4A7C15u);
            V->ph2[k] = V->ph[k] ^ 0x5A5A5A5Au;
        }
        V->rng = 0x2468ACE1 + (int32_t)vi * 7919;
        V->nz = 0x13579BDF + (int32_t)vi;
        V->init = 1;
    }
}

/* the next random wander target for one partial: a glide to it over n blocks (n random around the mean) */
static inline void stb_dice(int32_t *rng, const int16_t *val, int16_t *step, uint16_t *left, int32_t mean)
{
    uint32_t r = noise32(rng);
    int32_t target = (int32_t)(r >> 17) - 16384;        /* +-16384 */
    int32_t n = mean / 2 + (int32_t)((((r >> 3) & 1023u) * (uint32_t)mean) >> 10);   /* 0.5 .. 1.5 x the mean */
    if (n < 2)
        n = 2;
    *step = (int16_t)((target * 2 - *val) / n);         /* val is Q15 (+-32767) */
    *left = (uint16_t)n;
}

static void stab_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    stb_part_t *P = stb_of(t);
    const stb_trk_t *T = &P->t;
    stb_vc_t *V = &P->v[(uint32_t)(v - t->v) % NVOICE];
    int32_t acc[CTL], gw[STB_NP], sumw = 0;
    uint32_t i, k, incs[STB_NP];
    if (n > CTL)
        n = CTL;
    for (i = 0; i < n; i++)
        acc[i] = 0;
    /* the body: each partial weighted by its distance (octaves) from TONE: w = 0.1 + 0.9 / (1 + (BAND d)^2) */
    for (k = 0; k < STB_NP; k++) {
        uint32_t x = m->inc;
        int32_t w = 32768;
        if (k < DRW_NP) {
            while (x > DRW_FOLD_LIM[k])
                x >>= 1;
            incs[k] = drw_ratio(k, x);
        } else {
            incs[k] = x >> 2;                           /* LOW: 32' */
        }
        gw[k] = 0;
        if (!T->g[k])
            continue;
        if (T->band) {
            int32_t d = (int32_t)stb_log2q8(incs[k]) - (int32_t)T->lc, bd;
            if (d < 0)
                d = -d;
            bd = (T->band * d) >> 8;                    /* Q8: 256 = 1 */
            if (bd > 4000)
                bd = 4000;
            w = 3277 + (int32_t)((29491u * 65536u) / (uint32_t)(65536 + bd * bd));
        }
        gw[k] = mulq15(T->g[k], w);
        sumw += gw[k];
    }
    if (sumw > 0) {                                     /* keep the voice as loud as the registration, any TONE */
        int32_t s0 = 0, comp;
        for (k = 0; k < STB_NP; k++)
            s0 += T->g[k];
        comp = (int32_t)(((int64_t)s0 << 15) / sumw);
        if (comp > 32768 * 6)
            comp = 32768 * 6;                           /* (at most +15.6 dB) */
        for (k = 0; k < STB_NP; k++)
            gw[k] = (int32_t)(((int64_t)gw[k] * comp) >> 15);
    }
    for (k = 0; k < STB_NP; k++) {
        uint32_t inc = incs[k], inc2, ph = V->ph[k], ph2 = V->ph2[k];
        int32_t g1, g0 = V->gp[k], fq;
        if (!gw[k] && !g0) {
            V->ph[k] = ph + inc * n;
            V->ph2[k] = ph2 + inc * n;
            continue;
        }
        /* wander: level and pitch glide to random targets at random times, each partial on its own */
        if (!V->an[k]--)
            stb_dice(&V->rng, &V->av[k], &V->ad[k], &V->an[k], T->wn);
        if (!V->fn[k]--)
            stb_dice(&V->rng, &V->fv[k], &V->fd[k], &V->fn[k], T->wn);
        V->av[k] = (int16_t)clamp(V->av[k] + V->ad[k], -32767, 32767);
        V->fv[k] = (int16_t)clamp(V->fv[k] + V->fd[k], -32767, 32767);
        g1 = gw[k] + mulq15(gw[k], mulq15(T->wa, V->av[k]));
        if (g1 < 0)
            g1 = 0;
        fq = mulq15(T->wf, V->fv[k]);                   /* Q16 of the increment */
        inc2 = inc + (uint32_t)((int32_t)(inc >> 16) * (T->sp - fq));
        inc += (uint32_t)((int32_t)(inc >> 16) * fq);
        V->gp[k] = g1;
        if (T->sp) {                                    /* SPRD: two copies at half the gain */
            int32_t gq = (g0 >> 1) << 5, dg = (g1 >> 1) - (g0 >> 1);
            for (i = 0; i < n; i++) {
                ph += inc;
                ph2 += inc2;
                gq += dg;
                acc[i] += ((SINE[ph >> 22] + SINE[ph2 >> 22]) * (gq >> 5)) >> 15;
            }
        } else {
            int32_t gq = g0 << 5, dg = g1 - g0;
            for (i = 0; i < n; i++) {
                ph += inc;
                ph2 += inc2;
                gq += dg;
                acc[i] += (SINE[ph >> 22] * (gq >> 5)) >> 15;
            }
        }
        V->ph[k] = ph;
        V->ph2[k] = ph2;
    }
    {   /* the air stops with the key, not with the release: the record's noise ends where the dry stab was cut,
         * and only the body rings on (into the reverb) */
        int32_t a0 = V->ag, a1 = v->gate ? 32767 : a0 - 4500;
        if (a1 < 0)
            a1 = 0;
        V->ag = (uint16_t)a1;
        if (T->air && (a0 | a1)) {                      /* white noise, high-passed (two poles), top softened */
            int32_t nst = V->nz, h1 = V->h1, h2 = V->h2, lp = V->lp, ak = STB_AIRK, al0 = mulq15(T->air, a0);
            int32_t dal = (mulq15(T->air, a1) - al0) / (int32_t)n;
            for (i = 0; i < n; i++) {
                int32_t z = (int32_t)(noise32(&nst) >> 17) - 16384, y;
                h1 += mulq15(z - h1, ak);
                y = z - h1;
                h2 += mulq15(y - h2, ak);
                y -= h2;
                lp += ((y - lp) * 3) >> 2;              /* ~ -3 dB at 10 kHz: the old-sampler top */
                acc[i] += mulq15(lp, al0 + dal * (int32_t)i);
            }
            V->nz = nst;
            V->h1 = h1;
            V->h2 = h2;
            V->lp = lp;
        }
    }
    for (i = 0; i < n; i++)                             /* acc: Q15 with headroom to 4.0 */
        out[i] += mulq15(mulq15(acc[i] >> 1, amp_at(m, i)), VOICE_FS) << 1;
}

static const preset_t STAB_PRESETS[] = {
    /* HOUSE STAB: fitted on the Mac renderer to the record (spectrum over time, wander, smear, air, width) */
    {"HOUSE STAB", {5, 73, 71, 94, 81, 71, 90, 7}, {42, 64, 127, 58}, 0, 0, FX(0, 44, 0, 22)},
    {"DIRTY STAB", {5, 71, 60, 120, 90, 90, 120, 7}, {38, 64, 127, 58}, 0, 0, FX(20, 56, 0, 22)},
    {"DUSTY ORGAN", {5, 76, 30, 70, 60, 45, 60, 3}, {30, 64, 127, 60}, 0, 0, FX(3, 40, 0, 30)},
};

static const engine_t ENG_STAB = {
    "STAB", {"BODY", "DIRT"},
    {
        {"REG", F_ENUM, 0, 15, 5, N_DRW_REG, 0},
        {"TONE", F_CUTOFF, 0, 127, 73, 0, 0},
        {"BAND", F_PCT, 0, 127, 71, 0, 0},
        {"WOBL", F_PCT, 0, 127, 94, 0, 0},
        {"RATE", F_PCT, 0, 127, 81, 0, 0},
        {"SPRD", F_PCT, 0, 127, 71, 0, 0},
        {"AIR", F_PCT, 0, 127, 90, 0, 0},
        {"LOW", F_INT, 0, 8, 7, 0, 0},
    },
    STAB_PRESETS, sizeof(STAB_PRESETS) / sizeof(STAB_PRESETS[0]), -1, stab_note_on, stab_render,
    0xFB20, {P_E1, P_E3, P_E6, P_E0}, 0, 0, 0, stab_block,
};

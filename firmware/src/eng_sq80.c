/* SPDX-License-Identifier: GPL-3.0-only (this glue; the engine under sq80/ is SQ8L's, see sq80/PROVENANCE.md) */
/* (Magitrac build) SQ-80: the Ensoniq SQ-80 as Siegfried Kullmann's SQ8L plays it. sq80/ is SQ8L's engine, ported
 * from sq8l-revival (no licence: published for preservation; see sq80/PROVENANCE.md).
 *
 * Neither the wave ROM nor the programs are in the firmware: they live on the Magitrac server's SD card (/sq80) and come
 * over the USB-C link (sq80_link.c): the names at link-up, a program's 540-byte record when a track picks it, then
 * every ROM range its waves can read at any key (sq80_prog_regions: ~11 KB for an average program, 43 KB at most) into
 * a RAM cache the parts share. A note started before its program and waves are in is silent.
 *
 * PROG   the program, 0 .. the server's count - 1 (banks.bin: bank D's 40, then bank C's 128); the PRESETS list names
 *        them in a run of their own, SQ-80
 *
 * The voices ride SPAMPY's (POLY / MONO / LEGATO, glide, pitch bend, stealing, fades): each borrows one of NVOICE SQ-80
 * voice slots (~1.8 KB of state each) for as long as it sounds. Own envelopes (ownenv): the SQ-80's ENV 4 and DCA 4 are
 * the voice's amplitude, and the voice ends when they have. The mod wheel and pressure reach it as SQ8L's CC 1 and
 * channel pressure (the Prophet's per-part bytes, seq.c), pitch bend as its bend source; the pitch itself (glide, bend,
 * LFO, TUNE) is SPAMPY's, one offset in 1/256 semitone. Mono out: (L + R) / 2 of SQ8L's stereo amp. */
#define ENGI_SQ80 15u                 /* ENGINES[] (engines.c): SID's old number */
#define SQ_CACHE (64u * 1024u)        /* the wave cache (the pool) */
#define SQ_NE 24u                     /* cache entries: ranges of ROM */
#define SQ_NR 16                      /* ROM ranges a program can need (the factory's: 8 at most) */
#define SQ_MAXP 256u                  /* programs we can name (the server's banks.bin: 168) */
#define SQ_NAMES 3072u                /* names.txt (168 names: 1.5 KB) */

/* All of SQ8L's engine runs from SRAM on the FM-1 (.p5_text, in .data: copied at boot), as the Prophet's p5_samples:
 * from XIP 8 voices took ~70% of core 0 (2026-12-06), the stalls as the Prophet found them. A call from the XIP code
 * here into it goes through a pointer (SQ_FAR: beyond a direct call's reach); inside it the calls are near */
#ifdef __PI32V2__
#define SQ80_FN __attribute__((section(".p5_text")))
#define SQ_FAR(f) ({ __typeof__(&(f)) volatile sq_fp_ = &(f); sq_fp_; })
#else
#define SQ_FAR(f) (f)
#endif
#if defined(__PI32V2__) && MG_DLOG
#define SQ_PROF 1                     /* (FM-1_1027) the profile: TIMER4 around the voice's stages, into the debug log */
#endif

/* SQ8L's engine. On the FM-1 a unit of its own, built -O2 (sq80/sq80_all.c, tools/build.py SQ80_UNIT): only its
 * headers here. The host builds take the files here; each file's own helper macros go with it (two of them differ) */
#ifdef SQ80_UNIT
#include "sq80/sq80_voice.h"
#include "sq80/sq80_amp.h"
#include "sq80/sq80_env.h"
#else
#include "sq80/sq80_doc.c"
#include "sq80/sq80_filter.c"
#include "sq80/sq80_amp.c"
#include "sq80/sq80_env.c"
#undef ADD
#undef SUB
#undef MUL
#undef SHL
#include "sq80/sq80_lfo.c"
#undef ADD
#undef SUB
#undef MUL
#undef SHL
#undef NEG
#include "sq80/sq80_voice.c"
#undef MUL
#undef S8
#endif

/* ------------------------------------------------------------ the wave cache --- */
/* Entries are ranges of the ROM, each in one piece of sq_cache. The link fills an entry in order (sq80_link.c, the main
 * loop moves `filled` on once a window is whole); a region is served once it lies inside the filled part. An entry is
 * dropped only when no part's program, and no sounding voice's, has wanted it for a while (sq_wanted) */
typedef struct {
    uint32_t rom0, len;               /* ROM [rom0, rom0 + len) */
    uint32_t at;                      /* its place in sq_cache */
    volatile uint32_t filled;         /* bytes in, from rom0 */
    uint32_t seen;                    /* fm1_ms it was last wanted */
    volatile uint8_t on;
} sq_ent_t;
static uint8_t sq_cache[SQ_CACHE] __attribute__((section(".pool"), aligned(4)));
static sq_ent_t sq_ent[SQ_NE];

/* (render, control rate: an oscillator's wave at a new key) the cache's copy of a ROM region; 0 = not in (yet): the
 * oscillator stays silent for that note */
SQ80_FN const uint8_t *sq80_rom_region(uint32_t address, int32_t sizeLog2)
{
    uint32_t e = address + (1u << ((uint32_t)sizeLog2 & 31u)), i;
    for (i = 0; i < SQ_NE; i++) {
        const sq_ent_t *c = &sq_ent[i];
        if (c->on && address >= c->rom0 && e <= c->rom0 + c->filled)
            return sq_cache + c->at + (address - c->rom0);
    }
    return 0;
}

/* --------------------------------------------------------------- the parts --- */
typedef struct {
    uint8_t rec[2][SQ80_PROG_LEN];    /* two program records: voices fading out keep theirs while the next comes in */
    uint32_t rng[2][SQ_NR][2];        /* each one's ROM ranges (sq80_prog_regions) */
    volatile int16_t prog[2];         /* the program in each, -1 none */
    volatile uint8_t nrng[2];
    volatile uint8_t cur;             /* the record the part's notes start on */
    volatile int16_t live;            /* its program once its waves are in too, -1 none: notes play it */
    sq80_ctl_t ctl;                   /* the part's controllers (sq_block) */
} sq_part_t;
static sq_part_t sq_part[NPART] __attribute__((section(".pool"), aligned(4)));

/* the voice slots: the voice that has each (voice_t.s[0] = slot + 1), its part */
static sq80_voice_t sq_vs[NVOICE] __attribute__((section(".pool"), aligned(4)));
static voice_t *sq_vown[NVOICE];
static uint8_t sq_vpart[NVOICE];
static uint8_t sq_pend[NVOICE];       /* a note waiting for its slot's old one to fade out (sq_render, one block) */

/* the names (sq80_link.c fills them): F_ENUM names for PROG, the PRESETS list's run */
static char sq_names[SQ_NAMES] __attribute__((section(".pool")));
static const char *sq_name_p[SQ_MAXP];
static volatile uint16_t sq_nnames;   /* names known (0: none yet) */
static volatile uint16_t sq_nprog, sq_nameslen;   /* the server's programs, names.txt's length (sq80_link.c: SQINFO) */
static uint8_t sq_mode_due[NPART];    /* a program picked (ui.c sq_apply): MONO / POLY as its record says, once in */
#define SQ_ENG (NENGINES + 2u)        /* (ui.c base_at) an SQ-80 program in the PRESETS list */
static param_desc_t sq_prog_desc = {"PROG", F_INT, 0, 167, 0, 0, 0};

static uint32_t sq_total(void) { return sq_nnames; }   /* the SQ-80 run of the PRESETS list (0: none now) */
static const char *sq_name(uint32_t k) { return k < sq_nnames ? sq_name_p[k] : 0; }

static void sq_reset(void)                             /* (boot) nothing loaded */
{
    uint32_t p;
    for (p = 0; p < NPART; p++) {
        sq_part[p].prog[0] = sq_part[p].prog[1] = -1;
        sq_part[p].live = -1;
        sq_part[p].cur = 0;
        SQ_FAR(sq80_ctl_reset)(&sq_part[p].ctl);
    }
}

static int sq_slot_busy(uint32_t s)                    /* a voice of an SQ-80 part sounds on it */
{
    const voice_t *o = sq_vown[s];
    return o && o->active && (uint32_t)o->s[0] == s + 1u && sq_vpart[s] < NPART &&
           trk[sq_vpart[s]].engine == ENGI_SQ80 && ((sq_vs[s].active && !sq_vs[s].finished) || sq_pend[s]);
}
static sq80_voice_t *sq_slot_of(const voice_t *v)
{
    uint32_t s = (uint32_t)v->s[0] - 1u;
    return s < NVOICE && sq_vown[s] == v ? &sq_vs[s] : 0;
}
/* (main loop) a sounding voice plays this record: it must not be overwritten */
static int sq_rec_busy(const uint8_t *rec)
{
    uint32_t s;
    for (s = 0; s < NVOICE; s++)
        if (sq_slot_busy(s) && sq_vs[s].prog == rec)
            return 1;
    return 0;
}

/* SQ8L's level (its master 0.8 in) to ours: a typical program's note peaks near VOICE_FS, as the other engines' */
#define SQ_LEVEL (2.5f * (float)VOICE_FS / 32768.0f)

static void sq_note_on_body(track_t *t, voice_t *v);
static void sq_note_on(track_t *t, voice_t *v)
{
#ifdef SQ_PROF
    uint32_t t0 = fm1_ticks();
    sq_note_on_body(t, v);
    dp_start += fm1_ticks() - t0;
    dp_start_n++;
#else
    sq_note_on_body(t, v);
#endif
}
static void sq_note_on_body(track_t *t, voice_t *v)
{
    uint32_t p = (uint32_t)(t - trk), s;
    sq_part_t *P;
    sq80_voice_t *V;
    if (p >= NPART)
        return;
    P = &sq_part[p];
    V = sq_slot_of(v);
    if (!V) {                                          /* a slot of its own: a free one, else the oldest voice's */
        uint32_t best = NVOICE, age = 0xFFFFFFFFu;
        for (s = 0; s < NVOICE; s++) {
            if (!sq_slot_busy(s)) {
                best = s;
                break;
            }
            if (sq_vown[s]->age < age) {
                age = sq_vown[s]->age;
                best = s;
            }
        }
        DLOG(DL_SQ, best, v->note, best < NVOICE && sq_slot_busy(best) ? 2 : 1, p);
        if (best < NVOICE && sq_slot_busy(best)) {     /* (taken from a voice still sounding: it ends) */
            voice_t *o = sq_vown[best];
            o->s[0] = 0;
        }
        s = best;
        sq_vown[s] = v;
        sq_vpart[s] = (uint8_t)p;
        v->s[0] = (int32_t)s + 1;
        V = &sq_vs[s];
        SQ_FAR(sq80_voice_reset)(V);
        sq_pend[s] = 0;
    } else if (!V->active || V->finished) {
        DLOG(DL_SQ, v->s[0] - 1, v->note, 3, p);
        SQ_FAR(sq80_voice_reset)(V);                           /* (its last note ended: from nothing) */
        sq_pend[(uint32_t)v->s[0] - 1u] = 0;
    } else {                                           /* sounding: voice.c's retrigger (its key again) or steal */
        const uint8_t *rec = P->rec[P->cur];
        s = (uint32_t)v->s[0] - 1u;
        if (P->live >= 0 && P->live == t->p[P_E0] && V->progId == (uint32_t)P->live && V->key == (int32_t)v->note &&
            (int8_t)rec[0x174] <= 0) {                 /* its key again, VC off: on from where it is */
            DLOG(DL_SQ, s, v->note, 4, p);
            sq_pend[s] = 0;
            SQ_FAR(sq80_voice_continue)(V, rec, (uint32_t)P->live, (int32_t)v->note, (int32_t)v->vel);
            return;
        }
        DLOG(DL_SQ, s, v->note, 5, p);
        sq_pend[s] = 1;                                /* else the old note fades out over a block first (no cut) */
        return;
    }
    if (P->live < 0 || P->live != t->p[P_E0]) {        /* the program (or its waves) not in yet: silent */
        V->active = 0;
        return;
    }
    SQ_FAR(sq80_voice_start)(V, P->rec[P->cur], (uint32_t)P->live, (int32_t)v->note, (int32_t)v->vel, &P->ctl);
}

/* sq_note_on's waiting note: the old one fades out over this block (its pitch held), then the new one starts, from
 * the next block (0.73 ms late). VC on and the same key: SQ8L's restart of the same voice (its fade-in from silence,
 * after this fade-out); else a new note from nothing */
static void sq_pend_run(track_t *t, voice_t *v, sq80_voice_t *V, uint32_t s, int32_t *out, uint32_t n, const vmod_t *m)
{
    uint32_t p = (uint32_t)(t - trk), i;
    sq_part_t *P = &sq_part[p];
    if (V->active && !V->finished) {
        float buf[1u << CTL_LOG2], a = (float)m->amp0 * SQ_LEVEL, da = ((float)m->amp1 * SQ_LEVEL - a) / (float)n;
        for (i = 0; i < n; i++)
            buf[i] = 0.0f;
        SQ_FAR(sq80_voice_render)(V, &P->ctl, buf, n);
        for (i = 0; i < n; i++)
            out[i] += (int32_t)(buf[i] * (a + da * (float)i) * ((float)(n - 1u - i) / (float)n));
    }
    sq_pend[s] = 0;
    if (P->live < 0 || P->live != t->p[P_E0]) {
        V->active = 0;
        return;
    }
    if (!V->active || V->finished || V->progId != (uint32_t)P->live || V->key != (int32_t)v->note)
        SQ_FAR(sq80_voice_reset)(V);
    SQ_FAR(sq80_voice_start)(V, P->rec[P->cur], (uint32_t)P->live, (int32_t)v->note, (int32_t)v->vel, &P->ctl);
}

/* LEGATO (voice.c mono_play): a new key on the sounding voice, no envelope or LFO restart (SQ8L's mono legato) */
static void sq_legato(track_t *t, voice_t *v)
{
    sq80_voice_t *V = sq_slot_of(v);
    (void)t;
    if (V && V->active && !V->finished)
        SQ_FAR(sq80_voice_legato)(V, (int32_t)v->note, (int32_t)v->vel);
}

static void sq_block(track_t *t)                       /* the part's controllers, once a block */
{
    uint32_t p = (uint32_t)(t - trk);
    sq80_ctl_t *c;
    if (p >= NPART)
        return;
    c = &sq_part[p].ctl;
    c->ctrl[1] = (int16_t)p5_mw[p];                    /* the mod wheel (seq.c midi_cc) */
    c->ctrl[0x80] = (int16_t)p5_at[p];                 /* channel pressure */
    c->ctrl[0x81] = (int16_t)(t->bend / 64);           /* pitch bend as a source (-128 .. 127); its pitch is SPAMPY's */
}

static void sq_render_body(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
    uint32_t p = (uint32_t)(t - trk), i;
    sq80_voice_t *V = sq_slot_of(v);
    float buf[1u << CTL_LOG2], a, da;
    if (!V || p >= NPART || n > (1u << CTL_LOG2))
        return;
    if (sq_pend[(uint32_t)v->s[0] - 1u]) {
        sq_pend_run(t, v, V, (uint32_t)v->s[0] - 1u, out, n, m);
        return;
    }
    if (!V->active || V->finished)
        return;
    if (!v->gate && !V->released)
        SQ_FAR(sq80_voice_release)(V, &sq_part[p].ctl);
    V->pitch = (m->pitch16 - V->key * 16) * 16 + ((m->fine * 277) >> 8);   /* 1/256 semitone (fine: 236.7 a semitone) */
    for (i = 0; i < n; i++)
        buf[i] = 0.0f;
    SQ_FAR(sq80_voice_render)(V, &sq_part[p].ctl, buf, n);
    a = (float)m->amp0 * SQ_LEVEL;                     /* the voice's ramp (fades, LFO -> AMP), Q15 */
    da = ((float)m->amp1 * SQ_LEVEL - a) / (float)n;
    for (i = 0; i < n; i++)
        out[i] += (int32_t)(buf[i] * (a + da * (float)i));
}
static void sq_render(track_t *t, voice_t *v, int32_t *out, uint32_t n, const vmod_t *m)
{
#ifdef SQ_PROF
    uint32_t t0 = fm1_ticks(), d;
    sq_render_body(t, v, out, n, m);
    d = fm1_ticks() - t0;
    dp_sq_glue += d;                                   /* (the whole call; the stages are inside it) */
    dp_h_sq += d;
#else
    sq_render_body(t, v, out, n, m);
#endif
}
#ifdef SQ_PROF
SQ80_FN static uint32_t sq_prof_cal(void)              /* ticks for 64 timer reads, from SRAM as the stages read it */
{                                                      /* (fm1_ticks is always inline: fine from SRAM) */
    uint32_t t0 = fm1_ticks(), i, s = 0;
    for (i = 0; i < 64u; i++)
        s += fm1_ticks();
    return fm1_ticks() - t0 + (s & 0u);
}
#endif

static int sq_done(track_t *t, voice_t *v)            /* ENV 4 and the amp's tail are out (sq80_voice_render) */
{
    sq80_voice_t *V = sq_slot_of(v);
    (void)t;
    return !V || ((!V->active || V->finished) && !sq_pend[(uint32_t)v->s[0] - 1u]);
}

static const param_desc_t *sq_desc(const track_t *t, uint32_t k)   /* PROG named once the names are in */
{
    (void)t;
    return k == 0u ? &sq_prog_desc : 0;
}

static const engine_t ENG_SQ80 = {
    "SQ-80", {"PROGRAM", "-"},
    {
        {"PROG", F_INT, 0, SQ_MAXP - 1, 0, 0, 0},
        {"-", F_INT, 0, 0, 0, 0, 0}, {"-", F_INT, 0, 0, 0, 0, 0}, {"-", F_INT, 0, 0, 0, 0, 0},
        {"-", F_INT, 0, 0, 0, 0, 0}, {"-", F_INT, 0, 0, 0, 0, 0}, {"-", F_INT, 0, 0, 0, 0, 0},
        {"-", F_INT, 0, 0, 0, 0, 0},
    },
    0, 0, -1, sq_note_on, sq_render,
    0x5D7F, {P_E0, P_TFLT, P_CHOR, P_REV}, NVOICE,     /* HOME: the program, the track filter, chorus, reverb */
    .desc = sq_desc, .block = sq_block, .ownenv = 1, .done = sq_done,
};

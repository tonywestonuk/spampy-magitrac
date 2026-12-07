/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* I2S output (ALNK0 -> external codec) and the audio ISR: each half buffer is
 * rendered in blocks of CTL samples by mix_block (fx.c: events -> each synth part
 * -> dist -> level / pan -> sends -> drums -> buses -> master), then scaled to 24-bit stereo. */
/* registers: hal/fm1_audio.h */
#define HALF_WORDS (HALF_FRAMES * 2u)
#define OUT_SHIFT 7               /* Q15 -> 24-bit, -6 dBFS ceiling */

static int32_t abuf[2u * HALF_WORDS] __attribute__((aligned(4)));

/* diagnostics, kept across resets and UBOOT entry: read with `fm1t memr` */
#define DBG_MAGIC 0x44424731u                       /* "DBG1" */
struct felucca_dbg {
    uint32_t magic, halves, max_us, nested;
    volatile uint32_t in_audio;           /* TIMER5 reads it to decide what may nest in the render */
    uint32_t late, timer_irqs, ui_frames;
    uint32_t last_us, cpu_q8, boots;
    uint32_t stage, page, home;           /* where the main loop is (breadcrumbs) */
    uint32_t prev_stage, prev_page, prev_home, prev_rst, prev_frames;   /* as found at boot */
} felucca_dbg __attribute__((section(".noinit")));
static volatile uint32_t audio_halves, audio_max_us;
static volatile uint32_t t5_nested_ticks;              /* TIMER4 ticks TIMER5 spent nested in this ISR (main.c) */
#define SCOPE_N 512u
static int16_t scope_buf[SCOPE_N], scope_bufr[SCOPE_N];   /* left, right (the visualiser): the mix at full level */
static uint32_t scope_w;

#if MG_GAMES
static volatile uint32_t neon_audio_step, neon_audio_left;
static uint32_t neon_audio_phase;
static void neon_audio_trigger(uint32_t hz, uint32_t ms)
{
    neon_audio_phase = 0;
    neon_audio_step = (uint32_t)(((uint64_t)hz << 32) / FS);
    neon_audio_left = FS * ms / 1000u;
}
static void neon_audio_mix(int32_t *out, uint32_t n)
{
    uint32_t i;
    for (i = 0; i < n; i++) {
        int32_t sample, l, r;
        uint32_t left = neon_audio_left;
        if (!left) continue;
        neon_audio_phase += neon_audio_step;
        sample = (neon_audio_phase & 0x80000000u) ? 2200 : -2200;
        if (left < FS / 80u) sample = sample * (int32_t)left / (int32_t)(FS / 80u);
        sample = (sample * (int32_t)song.master_q12) >> 12;
        l = out[2u * i] + sample;
        r = out[2u * i + 1u] + sample;
        out[2u * i] = l > 32767 ? 32767 : l < -32768 ? -32768 : l;
        out[2u * i + 1u] = r > 32767 ? 32767 : r < -32768 ? -32768 : r;
        neon_audio_left = left - 1u;
    }
}
#endif /* MG_GAMES */

static void audio_block(int32_t *out, uint32_t n)       /* mix (fx.c), then Q15 -> 24 bit */
{
    uint32_t i;
    mix_block(out, n);
#if MG_GAMES
    neon_audio_mix(out, n);
#endif
#if FELUCCA_UAC
    uac_tap(usb_full_now ? usb_out : out, n);           /* the USB audio input: the master output, or at full level */
#endif
    for (i = 0; i < n; i++) {
        if (i & 1u)
        {
            scope_bufr[scope_w & (SCOPE_N - 1u)] = vis_tap[2u * i + 1u];   /* (fx.c: MASTER all the way up) */
            scope_buf[scope_w++ & (SCOPE_N - 1u)] = vis_tap[2u * i];
        }
        out[2u * i] <<= OUT_SHIFT;
        out[2u * i + 1u] <<= OUT_SHIFT;
    }
}

/* overload: shed_voice (voice.c) */
static volatile uint8_t shed_req;
static uint8_t shed_over;                      /* bit k: the half k halves ago was over 85 % */

void fm1_alnk0_irq(void)                       /* via isr_alnk0 (hal/fm1_isr.S) */
{
    uint8_t p;
    uint32_t t0;
#if MG_DLOG
    uint8_t dlc = dl_ctx;
    dl_ctx = 1;                                 /* (the debug log: the interrupts' ring) */
#endif
    felucca_dbg.in_audio = 1;                   /* first: TIMER5 nests from here on (main.c) */
    p = fm1_audio_pending();
    t0 = fm1_ticks();
    t5_nested_ticks = 0;
    fm1_audio_ack_aux(p);
    if (p & FM1_AUDIO_HALF) {
        uint32_t half = fm1_audio_free_half(), b, us;
        int32_t *o = &abuf[half * HALF_WORDS];
        if (shed_req) {
            shed_req = 0;
            shed_voice();
        }
#if FELUCCA_UAC
        uac_render_start();
        usb_full_now = (uint8_t)(usb_full && uac.feed);  /* menu USB AUDIO = FULL, while the computer records */
#endif
        for (b = 0; b < HALF_FRAMES; b += CTL)
            audio_block(o + 2u * b, CTL);
        fm1_audio_ack_half();
        audio_halves++;
#if FELUCCA_CPU1
        cpu1_load_half(HALF_FRAMES * 1000000u / FS);     /* core 1's load and core 0's wait for it (fx.c) */
#endif
        {   /* the deadline sees the render and TIMER5 nested in it (the USB audio stream); the load
             * figures the render alone (after Felucca 1.0) */
            uint32_t all = fm1_ticks() - t0;
            us = (all - t5_nested_ticks) / FM1_TICKS_PER_US;
            shed_over = (uint8_t)(shed_over << 1 | (all / FM1_TICKS_PER_US * 100u > (HALF_FRAMES * 1000000u / FS) * 85u));
#if MG_DLOG
            {   /* the debug log: this half's load as the shed sees it, % of its time */
                uint32_t pc = all / FM1_TICKS_PER_US * 100u / (HALF_FRAMES * 1000000u / FS);
                pc = pc > 255u ? 255u : pc;
                dl_pct_prev = dl_pct_last;
                dl_pct_last = (uint8_t)pc;
                if (pc >= dp_m_all) {                   /* the second's worst half so far: what it spent where (profile) */
                    uint32_t h = (HALF_FRAMES * 1000000u / FS) * FM1_TICKS_PER_US / 100u, x;   /* 1% of a half */
                    x = dp_h_sq / h, dp_m_sq = (uint8_t)(x > 255u ? 255u : x);
                    x = dp_h_units / h, dp_m_units = (uint8_t)(x > 255u ? 255u : x);
                    x = dp_h_fxpost / h, dp_m_fxpost = (uint8_t)(x > 255u ? 255u : x);
                    x = pc, dp_m_all = (uint8_t)x;
                }
                if (pc > dl_half_max)
                    dl_half_max = (uint8_t)pc;
                dp_h_sq = dp_h_units = dp_h_fxpost = 0;
                dp_halves++;
            }
#endif
        }
        if (us > audio_max_us)
            audio_max_us = us;
        if ((shed_over & 3u) == 3u)
            shed_req = 1;                               /* two in a row */
        song.cpu_q8 = (song.cpu_q8 * 15u + (us * 256u) / (HALF_FRAMES * 1000000u / FS)) / 16u;
        if (fm1_audio_free_half() != half)
            felucca_dbg.late++;                         /* the DMA moved on while we rendered */
        felucca_dbg.halves++;
        felucca_dbg.last_us = us;
        if (us > felucca_dbg.max_us)
            felucca_dbg.max_us = us;
        felucca_dbg.cpu_q8 = song.cpu_q8;
    }
    felucca_dbg.in_audio = 0;
#if MG_DLOG
    dl_ctx = dlc;
#endif
}
extern void isr_alnk0(void);

static void audio_init(void)                   /* hal/fm1_audio.h */
{
    uint32_t i;
    for (i = 0; i < 2u * HALF_WORDS; i++)
        abuf[i] = 0;
    fm1_audio_init(abuf, HALF_WORDS, isr_alnk0, 3);
}

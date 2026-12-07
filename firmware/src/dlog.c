/* SPDX-License-Identifier: GPL-3.0-only */
/* (Magitrac build) MG_DLOG: a debug log of what the voices did, to see what a performance over the USB-C link (where
 * the computer's USB is not) did to them: the notes and the pedal in, each voice started / released / ended, voices
 * taken (the shared budget, the overload's shed, the SQ-80's slots), the CPU, the link's state.
 *
 * Two rings of 8-byte records in one 4 KB block, laid out as the flash sector it is copied to: the main loop's, and the
 * interrupts' (the 10 kHz timer, where the link's and the jack's MIDI play, and the audio half, where an overload sheds
 * a voice). Neither interrupt writes while nested in the other (the timer only scans the keys while nested in the
 * render), so each ring has one writer at a time and nothing here masks an interrupt. dl_ctx says which is writing.
 *
 * When the link goes down (its cable out, to plug a computer in) dlog_io.c copies the block to the spare sector 0xFB000
 * (fm1_flash.h FL_DLOG), so it survives a power-off too; over USB tools/fm1_dlog.py reads that copy or the live one
 * (SysEx F0 7D 4D 47 02 04 src F7) and prints the two rings merged by time.
 *
 * This part comes before core.h (it defines DLOG; core.h's fallback makes it nothing in the host builds). */
#define DL_MAGIC 0x31474C44u                          /* "DLG1" */
#define DL_N0 330u                                    /* the main loop's records */
#define DL_N1 176u                                    /* the interrupts' */
enum {                                                /* the record types (tools/fm1_dlog.py names them) */
    DL_BOOT = 1,     /* -                                                                                    */
    DL_IN_ON,        /* track, note, velocity, the track's engine: a note-on reaching a track (seq.c midi_note) */
    DL_IN_OFF,       /* track, note, the pedal down (1: it waits), the track's engine                          */
    DL_PEDAL,        /* track, down                                                                           */
    DL_RESTRIKE,     /* track, note: played again under the pedal (its waiting note-off first)                */
    DL_SHED,         /* part << 4 | voice, note, the two halves' load before it (% of their time): overload   */
    DL_STEAL,        /* part << 4 | voice, its note, the new note (the requesting part for kind 2), kind:
                      * 1 the part's own voice restarted in place (budget), 2 another part's given up (budget),
                      * 3 the part's voices all busy (its oldest released, else oldest held but the bass)      */
    DL_VON,          /* part << 4 | voice, note, voices sounding (all parts), bit 0 it was sounding already    */
    DL_VREL,         /* part << 4 | voice, note, its stage (3 release, 4 given up)                             */
    DL_VEND,         /* part << 4 | voice, its note, its last stage seen, its gate then (1: ended while held)   */
    DL_CPU,          /* the highest half's load since the last, the mean (the screen's CPU), voices, core 1's
                      * share of the wait (%), every 250 ms while a voice sounds                               */
    DL_LATE,         /* halves the DMA overtook since the last                                                */
    DL_LINK,         /* its state now, before (0 off, 1 armed, 2 up)                                          */
    DL_SAVE,         /* - (copied to flash)                                                                    */
    DL_CLEAR,        /* - (the rings emptied over USB)                                                         */
    DL_SQ,           /* slot, note, how (1 a free slot, 2 a slot taken from a sounding voice, 3 its note had
                      * ended: from nothing, 4 its key again: on from where it is, 5 waits a block), part      */
    /* the profile (FM-1_1027), once a second while a voice sounds; u16 values as a | b << 8, c | d << 8; "per 64": TIMER4
     * ticks (24 MHz) per 64 samples (of one voice: per voice-sample; of the output: per output sample) */
    DL_P_SQ,         /* the SQ-80 voice's oscillators (DOC), its filter: per 64 voice-samples                  */
    DL_P_SQ2,        /* its control updates (envelopes, LFOs, every 2 ms), the rest (amp, fades, muffle, sum)   */
    DL_P_SQ3,        /* the glue around it (eng_sq80.c sq_render), voices sounding x 64 (the mean)               */
    DL_P_MIX,        /* core 0's units (the parts, the SQ-80 among them), the FX buses: per 64 output samples   */
    DL_P_MIX2,       /* before the units (events, the split), after the FX (master, limiter): per 64 output     */
    DL_P_MAX,        /* the worst half of the second: its load, the SQ-80's share, core 0's units', FX + after (%) */
    DL_P_CAL         /* a timer read (ticks per 64), an SQ-80 note start (sq_note_on, ticks, the mean)          */
};
typedef struct {
    uint32_t t;                                       /* fm1_ms << 8 | type */
    uint8_t a, b, c, d;
} dl_rec_t;
static struct {
    uint32_t magic, version, ms, shed, kills, late, max_us, w0, w1, saves, rsv[2];   /* (dlog_io.c fills the rest) */
    dl_rec_t ring0[DL_N0], ring1[DL_N1];
} dl;
typedef char dl_size_check[sizeof dl == 4096u ? 1 : -1];
static volatile uint32_t fm1_ms;                      /* (core.h's, declared again: this part comes first) */
static volatile uint8_t dl_ctx;                       /* 1 in an interrupt (audio.c, main.c): the second ring */
static volatile uint8_t dl_pct_prev, dl_pct_last, dl_half_max;   /* audio.c: the halves' load, with TIMER5 nested */
/* the profile's sums, TIMER4 ticks: written by the render (core 0; an SQ-80 on track 4 renders on core 1 and races
 * these: the test keeps it on 1-3), read and zeroed by dlog_poll each second */
volatile uint32_t dp_sq_ctrl, dp_sq_doc, dp_sq_filt, dp_sq_rest, dp_sq_smp;   /* sq80_voice.c (the -O2 unit: not static) */
static volatile uint32_t dp_sq_glue;                             /* eng_sq80.c */
static volatile uint32_t dp_start, dp_start_n;                   /* sq_note_on */
static volatile uint32_t dp_pre, dp_units0, dp_wait1, dp_fx, dp_post, dp_halves;   /* fx.c mix_block; audio.c */
static volatile uint32_t dp_h_sq, dp_h_units, dp_h_fxpost;       /* this half's (audio.c zeroes them) */
static volatile uint8_t dp_m_all, dp_m_sq, dp_m_units, dp_m_fxpost;   /* the worst half's, % of a half */

static void dl_put(uint32_t type, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    dl_rec_t *r;
    if (dl_ctx) {
        r = &dl.ring1[dl.w1 % DL_N1];
        dl.w1++;
    } else {
        r = &dl.ring0[dl.w0 % DL_N0];
        dl.w0++;
    }
    r->t = fm1_ms << 8 | (type & 255u);
    r->a = (uint8_t)a;
    r->b = (uint8_t)b;
    r->c = (uint8_t)c;
    r->d = (uint8_t)d;
}
#define DLOG(ty, a, b, c, d) dl_put((ty), (uint32_t)(a), (uint32_t)(b), (uint32_t)(c), (uint32_t)(d))

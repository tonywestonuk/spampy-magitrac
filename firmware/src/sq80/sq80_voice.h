/* (Magitrac build) SQ-80 engine: one voice, the SQ8L master's per-voice logic. Ported from sq8l-revival
 * src/engine/Master.cpp (SQ8L 0.91b by Siegfried Kullmann, unit plugCore / CplugMaster: startVoice, controlUpdate,
 * release, processVoice; no licence, see PROVENANCE.md).
 *
 * Changes from SQ8L: the host allocates the voices (SPAMPY's POLY / MONO / LEGATO, its stealing and fades), so
 * SQ8L's voice list, note stacks and fade-out slots are gone; a restruck voice continues from itself as SQ8L's own
 * stealStart does. The host also owns the pitch path: glide, pitch bend, its LFO and tune arrive as one offset in
 * 1/256 semitone (sq80_voice_t.pitch) in place of SQ8L's mod follower and bend; pitch bend stays a modulation
 * source. The output is mono, (L + R) / 2 of SQ8L's stereo amp. SQ8L's muffle (a high shelf on the mix, set by the
 * newest voice's program) runs on each voice instead: it is linear, and a part plays one program. */
#ifndef SQ80_VOICE_H
#define SQ80_VOICE_H
#include <stdint.h>
#include "sq80_doc.h"
#include "sq80_filter.h"
#include "sq80_lfo.h"
#include "sq80_env.h"
#include "sq80_amp.h"

#define SQ80_PROG_LEN 540

typedef struct {                 /* a part's MIDI controllers, the modulation sources 16..145 */
    int16_t ctrl[0x82];          /* CC 0..127, 0x80 channel pressure, 0x81 pitch bend / 64 */
} sq80_ctl_t;
void sq80_ctl_reset(sq80_ctl_t *c);   /* SQ8L's reset: all 0 but CC7 127, CC8 / CC74 / CC75 64 */

typedef struct {
    const uint8_t *prog;         /* the 540-byte program record the voice plays */
    uint32_t progId;             /* who it belongs to (a restruck voice continues from itself only for the same) */
    int32_t key, active, released, finished;
    int32_t ctrlCountdown, tickParity, tickCount, dca4Mode, bendActive;
    int32_t fading, fadeRemaining, fadeInLength;
    float fadeGain, fadeStep, fadeInStep;
    int32_t muffle;              /* the program's muffle ([0x13b] bit 2) */
    float mx1, mx2, my1, my2;
    int32_t pitch;               /* the host's pitch offset, 1/256 semitone */
    int32_t mod[16];             /* LFO 1-4, ENV 1-4, VEL, VEL2, KEY, KEY2, PRESS, MAT 1-3 */
    sq80_docv_t dv;
    sq80_docp_t dp;
    sq80_filt_t flt;
    sq80_amp_t amp;
    sq80_lfo_t lfo[4];
    sq80_env_t env[4];
} sq80_voice_t;

void sq80_voice_reset(sq80_voice_t *v);                     /* a fresh slot */
/* a note (SQ8L's startVoice for a new note: newNote, fullInit) */
void sq80_voice_start(sq80_voice_t *v, const uint8_t *prog, uint32_t progId, int32_t key, int32_t vel,
                      const sq80_ctl_t *c);
/* a legato note on a sounding voice (SQ8L's mono legato: no envelope or LFO restart) */
void sq80_voice_continue(sq80_voice_t *v, const uint8_t *prog, uint32_t progId, int32_t key, int32_t vel);
void sq80_voice_legato(sq80_voice_t *v, int32_t key, int32_t vel);
/* a mono voice back to a key still held (SQ8L's retarget: the velocity stays) */
void sq80_voice_retarget(sq80_voice_t *v, int32_t key);
void sq80_voice_release(sq80_voice_t *v, const sq80_ctl_t *c);
/* n samples added into out (mono, SQ8L's level: its master volume 0.8 included); sets finished at the end */
void sq80_voice_render(sq80_voice_t *v, const sq80_ctl_t *c, float *out, uint32_t n);
/* (for the host's wave cache) the ROM ranges [r[i][0], r[i][1]) a voice of this program can read, in address order */
int sq80_prog_regions(const uint8_t *prog, uint32_t (*r)[2], int max);
#endif

/* SPDX-License-Identifier: GPL-3.0-only */
/* (Magitrac build) SQ8L's engine (this folder: see PROVENANCE.md) as a unit of its own on the FM-1, built -O2 where the
 * rest of the firmware is -Os (tools/build.py): its voices are the heaviest per-sample code there (FM-1_1027's profile:
 * ~1,000 cycles a voice-sample at -Os). All of it runs from SRAM (.p5_text, see eng_sq80.c): eng_sq80.c calls in through
 * pointers (SQ_FAR) and this calls out only to sq80_rom_region (eng_sq80.c, in SRAM too). The host builds include these
 * files from eng_sq80.c instead (no SQ80_UNIT) */
#include <stdint.h>
#include "fm1_time.h"
#define SQ80_FN __attribute__((section(".p5_text")))
#define SQ_PROF 1                     /* (FM-1_1027 on) the profile's stage timers, into the debug log's sums (dlog.c) */
extern volatile uint32_t dp_sq_ctrl, dp_sq_doc, dp_sq_filt, dp_sq_rest, dp_sq_smp;

/* as eng_sq80.c includes them: each file's own helper macros go with it (two of them differ) */
#include "sq80_doc.c"
#include "sq80_filter.c"
#include "sq80_amp.c"
#include "sq80_env.c"
#undef ADD
#undef SUB
#undef MUL
#undef SHL
#include "sq80_lfo.c"
#undef ADD
#undef SUB
#undef MUL
#undef SHL
#undef NEG
#include "sq80_voice.c"

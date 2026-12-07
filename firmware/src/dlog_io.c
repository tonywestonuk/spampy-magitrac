/* SPDX-License-Identifier: GPL-3.0-only */
/* (Magitrac build) MG_DLOG, the rest (dlog.c has the rings): the main loop's look at the voices, the CPU and the link;
 * the copy to flash when the link goes down; the SysEx that reads it.
 *   F0 7D 4D 47 02 04 src F7    src 0: the flash copy, 1: the rings now. Answered in frames
 *                               F0 7D 4D 47 02 04 k n <bytes k * 112 .. packed 7 to 8: a byte of top bits, then the
 *                               7 bytes' low 7 bits> F7, k = 0 .. n - 1
 *                               src 2: empty the rings, 3: copy them to flash now; answered F0 7D 4D 47 02 04 7F src F7
 * After a voice changed, the poll sees it within a main-loop pass (a few ms); what changes and changes back between
 * two passes is seen as its last state (a voice restarted in place: a new start, its age changed). */
#define DL_FL_OFF FL_DLOG_LO
#define DL_CPU_MS 250u
static uint8_t dl_sh_on[NPART][NVOICE], dl_sh_gate[NPART][NVOICE], dl_sh_stage[NPART][NVOICE], dl_sh_note[NPART][NVOICE];
static uint32_t dl_sh_age[NPART][NVOICE];
static uint32_t dl_cpu_ms, dl_late_seen, dl_prof_ms, dl_cal;
static uint8_t dl_lk_seen, dl_started;

static void dl_hdr(void)
{
    dl.magic = DL_MAGIC;
    dl.version = 1;
    dl.ms = fm1_ms;
    dl.shed = shed_count;
    dl.kills = voice_kills;
    dl.late = felucca_dbg.late;
    dl.max_us = felucca_dbg.max_us;
}

static void dl_save(void)                             /* (main loop) the block into its sector: ~50 ms with the audio
                                                       * silenced (st_erase), so only when the link has just gone */
{
    DLOG(DL_SAVE, 0, 0, 0, 0);
    dl.saves++;
    dl_hdr();
    if (!flash_ok || st_erase(DL_FL_OFF))
        return;
    st_prog(DL_FL_OFF, &dl, sizeof dl);
}

static void dl_clear(void)
{
    uint8_t *b = (uint8_t *)dl.ring0;
    uint32_t i;
    for (i = 0; i < sizeof dl.ring0 + sizeof dl.ring1; i++)
        b[i] = 0;
    dl.w0 = dl.w1 = 0;
    DLOG(DL_CLEAR, 0, 0, 0, 0);
}

static uint32_t dl_per64(uint32_t ticks, uint32_t n)  /* ticks per 64 samples, as a u16 */
{
    uint32_t v = n ? (uint32_t)(((uint64_t)ticks * 64u) / n) : 0u;
    return v > 65535u ? 65535u : v;
}
#define DLOG16(ty, x, y) DLOG(ty, (x) & 255u, (x) >> 8, (y) & 255u, (y) >> 8)

static void dl_profile(void)                          /* (main loop, once a second while a voice sounds) */
{
    uint32_t f = irq_save(), ctrl = dp_sq_ctrl, doc = dp_sq_doc, filt = dp_sq_filt, rest = dp_sq_rest, vs = dp_sq_smp,
             glue = dp_sq_glue, st = dp_start, stn = dp_start_n, pre = dp_pre + dp_wait1, u0 = dp_units0, fx = dp_fx,
             post = dp_post, halves = dp_halves, ma = dp_m_all, ms = dp_m_sq, mu = dp_m_units, mf = dp_m_fxpost, smp, in;
    dp_sq_ctrl = dp_sq_doc = dp_sq_filt = dp_sq_rest = dp_sq_smp = dp_sq_glue = dp_start = dp_start_n = 0;
    dp_pre = dp_wait1 = dp_units0 = dp_fx = dp_post = dp_halves = 0;
    dp_m_all = dp_m_sq = dp_m_units = dp_m_fxpost = 0;
    irq_restore(f);
    smp = halves * HALF_FRAMES;
    in = ctrl + doc + filt + rest;
#ifdef SQ_PROF
    if (!dl_cal)
        dl_cal = SQ_FAR(sq_prof_cal)();
#endif
    DLOG16(DL_P_SQ, dl_per64(doc, vs), dl_per64(filt, vs));
    DLOG16(DL_P_SQ2, dl_per64(ctrl, vs), dl_per64(rest, vs));
    DLOG16(DL_P_SQ3, dl_per64(glue > in ? glue - in : 0u, vs), dl_per64(vs, smp) > 65535u ? 65535u : dl_per64(vs, smp));
    DLOG16(DL_P_MIX, dl_per64(u0, smp), dl_per64(fx, smp));
    DLOG16(DL_P_MIX2, dl_per64(pre, smp), dl_per64(post, smp));
    DLOG(DL_P_MAX, ma, ms, mu, mf);
    DLOG16(DL_P_CAL, dl_cal > 65535u ? 65535u : dl_cal, stn ? (st / stn > 65535u ? 65535u : st / stn) : 0u);
}

static void dlog_poll(void)                           /* (main loop) */
{
    uint32_t p, i, busy = 0, any = 0;
    if (!dl_started) {
        dl_started = 1;
        dl_late_seen = felucca_dbg.late;
        DLOG(DL_BOOT, 0, 0, 0, 0);
    }
    for (p = 0; p < NPART; p++)
        for (i = 0; i < NVOICE; i++) {
            const voice_t *v = &trk[p].v[i];
            busy += v->active && v->stage != 4u;
            any |= v->active;
        }
    for (p = 0; p < NPART; p++)
        for (i = 0; i < NVOICE; i++) {
            const voice_t *v = &trk[p].v[i];
            uint8_t on = v->active, g = v->gate, st = v->stage, nt = v->note;
            uint32_t age = v->age, pv = p << 4 | i;
            if (on && (!dl_sh_on[p][i] || dl_sh_age[p][i] != age))
                DLOG(DL_VON, pv, nt, busy, dl_sh_on[p][i]);
            else if (!on && dl_sh_on[p][i])
                DLOG(DL_VEND, pv, dl_sh_note[p][i], dl_sh_stage[p][i], dl_sh_gate[p][i]);
            else if (on && dl_sh_gate[p][i] && !g)
                DLOG(DL_VREL, pv, nt, st, 0);
            dl_sh_on[p][i] = on;
            dl_sh_gate[p][i] = g;
            dl_sh_stage[p][i] = st;
            dl_sh_note[p][i] = nt;
            dl_sh_age[p][i] = age;
        }
    if (any && fm1_ms - dl_cpu_ms >= DL_CPU_MS) {
        uint32_t c1 = 0;
#if FELUCCA_CPU1
        c1 = cpu1_wait_q8 * 100u >> 8;
#endif
        DLOG(DL_CPU, dl_half_max, song.cpu_q8 * 100u >> 8, busy, c1 > 255u ? 255u : c1);
        dl_half_max = 0;
        dl_cpu_ms = fm1_ms;
    }
    if (fm1_ms - dl_prof_ms >= 1000u) {               /* the profile: once a second while a voice sounds (else its
                                                       * sums are just dropped) */
        if (any)
            dl_profile();
        else {                                        /* (silent: start the next second's sums afresh) */
            uint32_t f = irq_save();
            dp_sq_ctrl = dp_sq_doc = dp_sq_filt = dp_sq_rest = dp_sq_smp = dp_sq_glue = dp_start = dp_start_n = 0;
            dp_pre = dp_wait1 = dp_units0 = dp_fx = dp_post = dp_halves = 0;
            dp_m_all = dp_m_sq = dp_m_units = dp_m_fxpost = 0;
            irq_restore(f);
        }
        dl_prof_ms = fm1_ms;
    }
    if (felucca_dbg.late != dl_late_seen) {
        uint32_t d = felucca_dbg.late - dl_late_seen;
        DLOG(DL_LATE, d > 255u ? 255u : d, 0, 0, 0);
        dl_late_seen = felucca_dbg.late;
    }
#if MG_LINK
    if (lk_state != dl_lk_seen) {
        uint32_t was = dl_lk_seen;
        DLOG(DL_LINK, lk_state, was, 0, 0);
        dl_lk_seen = lk_state;
        if (was == LK_UP)
            dl_save();                                /* the cable out: keep it for the computer */
    }
#endif
}

static void dl_sysex(uint32_t src)                    /* (main loop, ed_service) */
{
    uint8_t raw[112], r[8u + 128u + 1u];
    uint32_t k, j, q, n, m, p, top, frames = (sizeof dl + 111u) / 112u;
    if (src == 2u || src == 3u) {
        uint8_t a[9] = {0xF0, 0x7D, 0x4D, 0x47, 0x02, 0x04, 0x7F, (uint8_t)src, 0xF7};
        if (src == 2u)
            dl_clear();
        else
            dl_save();
        ota_wire_send(a, sizeof a);
        return;
    }
    if (src == 1u)
        dl_hdr();
    for (k = 0; k < frames; k++) {
        n = sizeof dl - k * 112u < 112u ? sizeof dl - k * 112u : 112u;
        if (src == 0u) {
            if (!flash_ok || st_read(DL_FL_OFF + k * 112u, raw, n))
                return;
        } else {
            for (j = 0; j < n; j++)
                raw[j] = ((const uint8_t *)&dl)[k * 112u + j];
        }
        p = 0;
        r[p++] = 0xF0u, r[p++] = 0x7Du, r[p++] = 0x4Du, r[p++] = 0x47u, r[p++] = 0x02u, r[p++] = 0x04u;
        r[p++] = (uint8_t)k, r[p++] = (uint8_t)frames;
        for (j = 0; j < n; j += 7u) {
            m = n - j < 7u ? n - j : 7u;
            for (top = 0, q = 0; q < m; q++)
                top |= (uint32_t)(raw[j + q] >> 7) << q;
            r[p++] = (uint8_t)top;
            for (q = 0; q < m; q++)
                r[p++] = raw[j + q] & 0x7Fu;
        }
        r[p++] = 0xF7u;
        if (ota_wire_send(r, p))
            return;
    }
}

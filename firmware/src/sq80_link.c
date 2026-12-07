/* SPDX-License-Identifier: GPL-3.0-only */
/* (Magitrac build) SQ-80 over the USB-C link: the data eng_sq80.c plays, from the Magitrac server's SD card
 * (magitrac_server_s3/sq80_serve.cpp holds the three files in its PSRAM, so it answers at the link's pace).
 *
 * Frames (link.c):
 *   12 SQREQ from us: 1 INFO / 2 GET file (0 waverom.bin, 1 banks.bin, 2 names.txt), offset (3 groups), length (2).
 *   13 SQINFO: status (0 ready, 2 no SQ-80 files on the card), the programs (2 groups), the ROM's length (3), names.txt's
 *      length (2).
 *   14 SQDATA: file, offset (3 groups), then the bytes from there, packed 7 to 8 as SFDATA, up to 96 a frame.
 *
 * All in the main loop (sq_poll), one GET at a time, up to 64 frames' worth (a window; the link's ISR files the frames,
 * sq_rx, and marks each piece in): first INFO, then the names, then for every SQ-80 part whose PROG isn't playing yet
 * its program record (into the record its voices don't use) and its waves' ROM ranges, a window at a time, into the
 * cache. Once all of them are in, the part's notes play the program (sq_part.live). A window not whole within 300 ms
 * is asked for again. The link going down keeps what came (the files don't change under a running server) and asks
 * for INFO again when it's back. */
#if MG_LINK
#define SQ_CHUNK 96u
#define SQ_WIN (64u * SQ_CHUNK)
enum { SQX_NONE, SQX_NAMES, SQX_REC, SQX_ROM };

static volatile uint8_t sq_info;                      /* 0 not known, 1 the server has the files, 2 it hasn't */
/* the GET under way: the file range its window waits for, where the bytes go, the pieces in */
static volatile uint8_t sq_x_on, sq_x_file;
static volatile uint32_t sq_x_off, sq_x_len;
static uint8_t *volatile sq_x_dst;
static volatile uint64_t sq_x_got;
static uint8_t sq_x_kind, sq_x_part, sq_x_buf, sq_x_ent, sq_x_tries, sq_was_up;
static uint32_t sq_x_ms, sq_ask_ms;

static uint32_t sq_g7(const uint8_t *p, uint32_t k)   /* k 7-bit groups, low first */
{
    uint32_t v = 0, i;
    for (i = 0; i < k; i++)
        v |= (uint32_t)(p[i] & 0x7Fu) << (7u * i);
    return v;
}

static void sq_rx(uint32_t type, const uint8_t *p, uint32_t n)   /* (link ISR) SQINFO, SQDATA */
{
    if (type == 13u && n >= 8u) {                     /* status, programs (2), ROM length (3), names' length (2) */
        sq_nprog = (uint16_t)sq_g7(p + 1, 2);
        sq_nameslen = (uint16_t)sq_g7(p + 6, 2);
        sq_info = p[0] == 0u && sq_nprog ? 1u : 2u;
    } else if (type == 14u && n > 4u && sq_x_on && p[0] == sq_x_file) {
        uint32_t off = sq_g7(p + 1, 3), k = 0, i, j, r;
        uint8_t d[SQ_CHUNK];
        for (i = 4; i < n && k < SQ_CHUNK;) {        /* unpack 7 -> 8 */
            uint32_t hi = p[i++];
            for (j = 0; j < 7u && i < n && k < SQ_CHUNK; j++)
                d[k++] = (uint8_t)(p[i++] | ((hi >> j) & 1u) << 7);
        }
        if (off < sq_x_off || off + k > sq_x_off + sq_x_len || (off - sq_x_off) % SQ_CHUNK)
            return;
        r = off - sq_x_off;
        for (j = 0; j < k; j++)
            sq_x_dst[r + j] = d[j];
        sq_x_got |= 1ull << (r / SQ_CHUNK);
    }
}

static int sq_send(const uint8_t *f, uint32_t n)      /* hand lk_poll a request; 0 = the last one not gone yet */
{
    uint32_t i;
    if (lk_sq_n || lk_state != LK_UP)
        return 0;
    fm1_irq_off();
    for (i = 0; i < n; i++)
        lk_sq_req[i] = f[i];
    lk_sq_n = (uint8_t)n;
    fm1_irq_on();
    return 1;
}
static int sq_get_send(void)                          /* the window's GET */
{
    uint32_t o = sq_x_off, l = sq_x_len;
    uint8_t f[8] = {12u, 2u, sq_x_file, (uint8_t)(o & 0x7Fu), (uint8_t)((o >> 7) & 0x7Fu), (uint8_t)((o >> 14) & 0x7Fu),
                    (uint8_t)(l & 0x7Fu), (uint8_t)((l >> 7) & 0x7Fu)};
    if (!sq_send(f, 8u))
        return 0;
    sq_x_ms = fm1_ms;
    return 1;
}
static void sq_get(uint32_t kind, uint32_t file, uint32_t off, uint32_t len, uint8_t *dst)   /* a window, asked for */
{
    fm1_irq_off();
    sq_x_file = (uint8_t)file;
    sq_x_off = off;
    sq_x_len = len;
    sq_x_dst = dst;
    sq_x_got = 0;
    sq_x_on = 1;
    fm1_irq_on();
    sq_x_kind = (uint8_t)kind;
    sq_x_tries = 0;
    sq_x_ms = fm1_ms - 1000u;
    sq_get_send();
}
static int sq_x_whole(void)
{
    uint32_t pieces = (sq_x_len + SQ_CHUNK - 1u) / SQ_CHUNK;
    uint64_t m;
    fm1_irq_off();
    m = sq_x_got;
    fm1_irq_on();
    return m == (pieces >= 64u ? ~0ull : (1ull << pieces) - 1u);
}
static void sq_x_stop(void)
{
    fm1_irq_off();
    sq_x_on = 0;
    fm1_irq_on();
    sq_x_kind = SQX_NONE;
}

static void sq_names_parse(uint32_t len)              /* names.txt: a name a line, its programs' order */
{
    uint32_t i, n = 0, at = 0;
    if (len >= SQ_NAMES)
        len = SQ_NAMES - 1u;
    sq_names[len] = 0;
    for (i = 0; i <= len && n < SQ_MAXP && n < sq_nprog; i++) {
        char c = sq_names[i];
        if (c == '\n' || c == '\r' || c == 0) {
            sq_names[i] = 0;
            if (i > at || c == '\n') {
                sq_name_p[n++] = sq_names + at;
                if (c == '\r' && i + 1u <= len && sq_names[i + 1u] == '\n')
                    i++;
            }
            at = i + 1u;
        } else if (c >= 'a' && c <= 'z') {
            sq_names[i] = (char)(c - 32);                /* (the screens' fonts: capitals) */
        } else if (c < 32 || c > 126) {
            sq_names[i] = '?';
        }
    }
    while (n < sq_nprog && n < SQ_MAXP)              /* (fewer lines than programs: numbers) */
        sq_name_p[n++] = "?";
    sq_prog_desc.max = (int16_t)(n - 1u);
    sq_prog_desc.names = sq_name_p;
    sq_prog_desc.fmt = F_ENUM;
    sq_nnames = (uint16_t)n;
}

/* ------------------------------------------------------ the cache's entries --- */
/* the ranges the parts' programs and the sounding voices' records need: wanted now (the others may go after 250 ms) */
static void sq_wanted(void)
{
    uint32_t p, b, r, i, s, now = fm1_ms;
    for (p = 0; p < NPART; p++) {
        const sq_part_t *P = &sq_part[p];
        for (b = 0; b < 2u; b++) {
            int want = trk[p].eng_req == ENGI_SQ80 && !is_drum(&trk[p]) && P->prog[b] >= 0 &&
                       (b == P->cur || P->prog[b] == trk[p].p[P_E0]);
            for (s = 0; !want && s < NVOICE; s++)
                want = sq_slot_busy(s) && sq_vs[s].prog == P->rec[b];
            if (!want)
                continue;
            for (r = 0; r < P->nrng[b]; r++)
                for (i = 0; i < SQ_NE; i++)
                    if (sq_ent[i].on && sq_ent[i].rom0 <= P->rng[b][r][0] &&
                        sq_ent[i].rom0 + sq_ent[i].len >= P->rng[b][r][1])
                        sq_ent[i].seen = now;
        }
    }
}
static int sq_ent_find(uint32_t a, uint32_t e)        /* an entry holding [a, e), whole or still coming; -1 none */
{
    uint32_t i;
    for (i = 0; i < SQ_NE; i++)
        if (sq_ent[i].on && sq_ent[i].rom0 <= a && sq_ent[i].rom0 + sq_ent[i].len >= e)
            return (int)i;
    return -1;
}
static int sq_gap(uint32_t len, uint32_t *at)         /* a free piece of the cache this long (first fit) */
{
    uint32_t pos = 0, i, best, bat;
    for (;;) {                                        /* the entries in place order, from pos */
        best = SQ_NE;
        bat = SQ_CACHE;
        for (i = 0; i < SQ_NE; i++)
            if (sq_ent[i].on && sq_ent[i].at >= pos && sq_ent[i].at < bat) {
                bat = sq_ent[i].at;
                best = i;
            }
        if (bat - pos >= len) {
            *at = pos;
            return 1;
        }
        if (best == SQ_NE)
            return 0;
        pos = (sq_ent[best].at + sq_ent[best].len + 3u) & ~3u;
    }
}
static int sq_ent_new(uint32_t a, uint32_t e)         /* an entry for [a, e), room made; -1 the cache can't */
{
    uint32_t i, at, now = fm1_ms, len = e - a;
    int slot = -1;
    if (len > SQ_CACHE)
        return -1;
    for (;;) {
        uint32_t old = SQ_NE, age = 0;
        for (i = 0; i < SQ_NE && slot < 0; i++)
            if (!sq_ent[i].on)
                slot = (int)i;
        if (slot >= 0 && sq_gap(len, &at))
            break;
        for (i = 0; i < SQ_NE; i++)                   /* make room: the longest unwanted one goes */
            if (sq_ent[i].on && now - sq_ent[i].seen > 250u && now - sq_ent[i].seen >= age) {
                age = now - sq_ent[i].seen;
                old = i;
            }
        if (old == SQ_NE)
            return -1;
        fm1_irq_off();
        sq_ent[old].on = 0;
        fm1_irq_on();
    }
    sq_ent[slot].rom0 = a;
    sq_ent[slot].len = len;
    sq_ent[slot].at = at;
    sq_ent[slot].filled = 0;
    sq_ent[slot].seen = now;
    __asm__ volatile("" ::: "memory");
    sq_ent[slot].on = 1;
    return slot;
}

/* ---------------------------------------------------------------- the poll --- */
static void sq_x_done(void)                           /* the window is whole */
{
    uint32_t k = sq_x_kind;
    if (k == SQX_NAMES) {
        sq_names_parse(sq_nameslen);
    } else if (k == SQX_REC) {
        sq_part_t *P = &sq_part[sq_x_part % NPART];
        uint32_t b = sq_x_buf & 1u, prog = sq_x_off / SQ80_PROG_LEN;
        P->nrng[b] = (uint8_t)SQ_FAR(sq80_prog_regions)(P->rec[b], P->rng[b], SQ_NR);
        P->prog[b] = (int16_t)prog;
    } else if (k == SQX_ROM) {
        sq_ent_t *c = &sq_ent[sq_x_ent % SQ_NE];
        __asm__ volatile("" ::: "memory");          /* (the bytes before the mark) */
        c->filled += sq_x_len;
    }
    sq_x_stop();
}

/* part p: its PROG loaded; 1 = a GET went out for it (nothing else this pass) */
static int sq_part_poll(uint32_t p)
{
    sq_part_t *P = &sq_part[p];
    int32_t want = trk[p].p[P_E0];
    uint32_t b, r;
    if (trk[p].eng_req != ENGI_SQ80 || is_drum(&trk[p]) || want < 0 || want >= (int32_t)sq_nprog)
        return 0;
    if (P->live == want)
        return 0;
    if (P->prog[P->cur] == want)                      /* the record is the one the notes start on: its waves */
        b = P->cur;
    else if (P->prog[P->cur ^ 1u] == want)
        b = P->cur ^ 1u;
    else {                                            /* the record: into the one no sounding voice plays */
        b = P->prog[P->cur] < 0 ? P->cur : P->cur ^ 1u;
        if (sq_rec_busy(P->rec[b]))
            return 0;                                 /* (voices of an older program still fading: soon) */
        fm1_irq_off();
        if (P->live >= 0 && b == P->cur)
            P->live = -1;
        P->prog[b] = -1;
        fm1_irq_on();
        sq_x_part = (uint8_t)p;
        sq_x_buf = (uint8_t)b;
        sq_get(SQX_REC, 1u, (uint32_t)want * SQ80_PROG_LEN, SQ80_PROG_LEN, P->rec[b]);
        return 1;
    }
    for (r = 0; r < P->nrng[b]; r++) {                /* its ranges: an entry each, and filled */
        uint32_t a = P->rng[b][r][0], e = P->rng[b][r][1];
        int i = sq_ent_find(a, e);
        if (i < 0)
            i = sq_ent_new(a, e);
        if (i < 0)
            continue;                                 /* (the cache is full of what's wanted: those zones silent) */
        sq_ent[i].seen = fm1_ms;
        if (sq_ent[i].filled < sq_ent[i].len) {
            uint32_t f = sq_ent[i].filled, n = sq_ent[i].len - f;
            sq_x_ent = (uint8_t)i;
            sq_get(SQX_ROM, 0u, sq_ent[i].rom0 + f, n < SQ_WIN ? n : SQ_WIN, sq_cache + sq_ent[i].at + f);
            return 1;
        }
    }
    fm1_irq_off();                                    /* all in: the notes play it */
    P->cur = (uint8_t)b;
    P->live = (int16_t)want;
    if (sq_mode_due[p]) {                             /* just picked: MONO (legato, as SQ8L's mono) or POLY */
        sq_mode_due[p] = 0;
        trk[p].p[P_VOICE] = (int8_t)P->rec[b][0x172] > 0 ? V_LEGATO : V_POLY;
    }
    fm1_irq_on();
    return 0;
}

static void sq_poll(void)                             /* main loop */
{
    uint32_t p;
    if (lk_state != LK_UP) {
        if (sq_was_up)
            sq_x_stop();
        sq_was_up = 0;
        return;
    }
    if (!sq_was_up) {                                 /* (back up: INFO again) */
        sq_was_up = 1;
        sq_info = 0;
        sq_ask_ms = fm1_ms - 1000u;
    }
    if (sq_info == 0u) {
        if (fm1_ms - sq_ask_ms >= 500u) {
            static const uint8_t f[2] = {12u, 1u};
            if (sq_send(f, 2u))
                sq_ask_ms = fm1_ms;
        }
        return;
    }
    if (sq_info != 1u)
        return;
    if (sq_x_on) {
        if (sq_x_whole()) {
            sq_x_done();
        } else {
            if (fm1_ms - sq_x_ms > 300u) {            /* pieces lost: the window again */
                if (sq_x_tries++ > 8u) {
                    sq_x_stop();                      /* (given up: asked again from the top) */
                    sq_info = 0;
                    return;
                }
                sq_get_send();
            }
            return;
        }
    }
    sq_wanted();
    if (!sq_nnames && sq_nameslen) {
        uint32_t n = sq_nameslen < SQ_NAMES - 1u ? sq_nameslen : SQ_NAMES - 1u;
        if (n > SQ_WIN)
            n = SQ_WIN;
        sq_get(SQX_NAMES, 2u, 0u, n, (uint8_t *)sq_names);
        return;
    }
    for (p = 0; p < NPART; p++)
        if (sq_part_poll((TSEL - trk + p) % NPART))   /* (the selected track's first) */
            return;
}
#endif /* MG_LINK */

/* SPDX-License-Identifier: GPL-3.0-only */
/* (Magitrac build) SOUNDFONTS: the SoundFonts on the Magitrac server's SD card, on the PRESETS knob after the user
 * presets, one entry per FILE. The server lists every preset of every file and converts one on demand into a
 * SAMPLE user slot image (magitrac_server_s3/sf2_convert.cpp: up to 16 zones of IMA ADPCM, the slot format
 * eng_sample.c reads).
 *
 * The owner's flow (2026-12-06): nothing is converted or sent until a sound is chosen with SEL.
 *   - The PRESETS knob landing on a file only names it ("SGM" over "FILE 3/182"); the track plays on as it was.
 *   - On a track resting on a file or playing a soundfont, the SEL button flashes ("press me"). Tapped, it lights:
 *     the PRESETS knob steps through the sounds in that file ("PIANO 1" over "SGM 1/280"), still loading nothing.
 *   - SEL tapped again (lit): the sound shown loads, and the knob stays on the sounds, to try another.
 *   - HOME (lit): back to the files, nothing loaded.
 *   SEL does nothing else (the owner's call: no SEL pages, key layer, FX + SEL or SAVE + SEL); another track drops it.
 * Loading puts the sound into the selected track's own slot (track 1 -> USR1 ... track 4 -> USR4) and sets the track
 * to SAMPLE on that slot. A slot already holding that sound (its id in the header's last 32
 * bytes) is just selected. Otherwise, under a popup: the server converts it (or takes it from its card's cache), the
 * slot's sectors are erased (the audio is silent meanwhile, as for any flash write), the image comes over the link a
 * sector at a time (two buffers: the next sector arrives while this one is written), the data's CRC is checked and
 * the header written last, so a slot is never half valid. All of it runs in the main loop; the link's ISR files the
 * frames (sf_rx) and sends our requests. Frames: link.c types 6 to 9. Not in songs: a soundfont is a panel pick
 * only (pc_of_track: no Program Change). */
#if MG_SFONT
#define SF_SEC 4096u
#define SF_CHUNK 96u                                  /* the image bytes an SFDATA frame carries */
#define SF_NC 24u                                     /* (the browser's rows, the slots, the one shown) */
#define SF_EXT_OFF 480u
#define SF_EXT_MAGIC 0x544E4653u                      /* "SFNT" */
#define SF_NONE 0xFFFFu
typedef struct {
    uint32_t magic, id;
    uint16_t entry, rsv;
    char name[20];
} sf_ext_t;                                           /* the header's last 32 bytes (the server's SfSlotExt) */

/* The server's files, all of them, fetched once at link-up (FILES: about five a frame, from its memory, no card
 * read), so the files list never waits; the sounds' names as they're shown (NAMES: up to four a frame, of one file). */
typedef struct {
    uint16_t first, count;                            /* its first sound's number, its sounds */
    char name[17];
} sf_file_t;
#define SF_FMAX 256u                                  /* (the server lists up to 256: SF_MAX_FILES) */
static sf_file_t sf_files[SF_FMAX] __attribute__((section(".pool")));   /* (ISR fills, in order; IRQs off to read) */
static volatile uint16_t sf_fgot;                     /* how many of them we have (from 0) */
typedef struct {
    uint16_t n;
    uint32_t id;
    uint8_t ok;
    char name[21];
} sf_nm_t;
static sf_nm_t sf_nc[SF_NC];                          /* sounds' names (ISR fills, the main loop reads, IRQs off) */
typedef struct {
    uint16_t n, file, first, count;                   /* a sound: its number, its file, the file's first, its sounds */
    uint32_t id;
    char name[21], fname[17];
} sf_rec_t;
static uint8_t sf_nc_next;
static volatile uint16_t sf_tot, sf_nfiles;           /* sounds and files on the server */
static volatile uint8_t sf_tot_st;                    /* 0 not asked, 1 known, 2 the server is still listing */
static volatile uint8_t sf_nc_new;                    /* files or names came in: redraw */
static volatile uint8_t sf_asking;                    /* a FILES / NAMES out, until its answer (sf_rx) or 250 ms */
static uint32_t sf_ask_ms, sf_tot_ms;
static uint8_t sf_was_up;

static volatile uint8_t sf_st_seq, sf_st_status;      /* the last SFSTAT */
static volatile uint16_t sf_st_n;
static volatile uint32_t sf_st_len;

static uint8_t sf_buf[2][SF_SEC] __attribute__((section(".pool"), aligned(4)));
static volatile uint32_t sf_wbase[2], sf_wlen[2];      /* the image range each buffer waits for */
static volatile uint64_t sf_wgot[2];                   /* its SF_CHUNK pieces in */
static volatile uint8_t sf_won[2];
static uint8_t sf_hdr[512] __attribute__((section(".pool"), aligned(4)));

static uint8_t sf_in_trk;                              /* SEL lit: the PRESETS knob in track sf_in_trk - 1's file */
static uint8_t sf_b_on, sf_b_trk, sf_b_byfile;         /* browsing: a knob on a soundfont, not loaded yet */
static uint16_t sf_b_file, sf_b_n;                     /* (sf_b_n SF_NONE: the file's first sound, not known yet) */
static uint8_t sf_go;                                  /* SEL lit, tapped: load the sound shown (sf_poll) */

static uint32_t sf_g7(const uint8_t *p, uint32_t k)   /* k 7-bit groups, low first */
{
    uint32_t v = 0, i;
    for (i = 0; i < k; i++)
        v |= (uint32_t)(p[i] & 0x7Fu) << (7u * i);
    return v;
}

static void sf_rx(uint32_t type, const uint8_t *p, uint32_t n)   /* (link ISR) */
{
    uint32_t i;
    if (type == 10u && n >= 1u) {                     /* SFFILES: status, f, files, sounds (2 groups each), then from f:
                                                       * first sound, sounds (2 groups each), name, 0 */
        uint32_t st = p[0], f, j;
        if (st == 1u) {
            sf_tot_st = 2;                            /* (still listing: ask again) */
            return;
        }
        sf_asking = 0;
        if (st == 2u || n < 7u) {
            sf_tot = sf_nfiles = sf_fgot = 0;
            sf_tot_st = 1;
            return;
        }
        f = sf_g7(p + 1, 2);
        sf_nfiles = (uint16_t)sf_g7(p + 3, 2);
        sf_tot = (uint16_t)sf_g7(p + 5, 2);
        sf_tot_st = 1;
        if (f != sf_fgot)
            return;                                   /* (in order only) */
        for (i = 7u; i + 4u < n && f < SF_FMAX; f++) {
            sf_file_t *e = &sf_files[f];
            e->first = (uint16_t)sf_g7(p + i, 2);
            e->count = (uint16_t)sf_g7(p + i + 2, 2);
            for (i += 4u, j = 0; i < n && p[i] && j < 16u; i++)
                e->name[j++] = (p[i] >= 32u && p[i] < 127u) ? (char)p[i] : '?';
            e->name[j] = 0;
            while (i < n && p[i])
                i++;
            i++;                                      /* (its 0) */
        }
        sf_fgot = (uint16_t)f;
        sf_nc_new = 1;
    } else if (type == 11u && n >= 5u) {              /* SFNAMES: n, sounds (2 groups each), how many, then each: id
                                                       * (5 groups), name, 0 */
        uint32_t num = sf_g7(p, 2), cnt = p[4], c, k, at;
        sf_asking = 0;
        for (i = 5u, c = 0; c < cnt && i + 5u <= n; c++, num++) {
            sf_nm_t *e;
            at = SF_NC;
            for (k = 0; k < SF_NC; k++)
                if (sf_nc[k].ok && sf_nc[k].n == num)
                    at = k;
            if (at == SF_NC) {
                at = sf_nc_next;
                sf_nc_next = (uint8_t)((sf_nc_next + 1u) % SF_NC);
            }
            e = &sf_nc[at];
            e->n = (uint16_t)num;
            e->id = sf_g7(p + i, 5);
            for (i += 5u, k = 0; i < n && p[i] && k < 20u; i++)
                e->name[k++] = (p[i] >= 32u && p[i] < 127u) ? (char)p[i] : '?';
            e->name[k] = 0;
            while (i < n && p[i])
                i++;
            i++;
            e->ok = 1;
        }
        sf_nc_new = 1;
    } else if (type == 8u && n >= 6u) {
        if (p[0] == 3u) {                             /* (the server's list changed: fetch it afresh) */
            for (i = 0; i < SF_NC; i++)
                sf_nc[i].ok = 0;
            sf_fgot = 0;
            sf_tot_st = 0;
        }
        sf_st_status = p[0];
        sf_st_n = (uint16_t)sf_g7(p + 1, 2);
        sf_st_len = sf_g7(p + 3, 3);
        sf_st_seq++;
    } else if (type == 9u && n > 4u) {
        uint32_t off = sf_g7(p, 3), w, k = 0, j;
        uint8_t d[SF_CHUNK];
        for (i = 3; i < n && k < SF_CHUNK;) {           /* unpack 7 -> 8 */
            uint32_t hi = p[i++];
            for (j = 0; j < 7u && i < n && k < SF_CHUNK; j++)
                d[k++] = (uint8_t)(p[i++] | ((hi >> j) & 1u) << 7);
        }
        for (w = 0; w < 2u; w++) {
            uint32_t b = sf_wbase[w], r;
            if (!sf_won[w] || off < b || off + k > b + sf_wlen[w] || (off - b) % SF_CHUNK)
                continue;
            r = off - b;
            for (j = 0; j < k; j++)
                sf_buf[w][r + j] = d[j];
            sf_wgot[w] |= 1ull << (r / SF_CHUNK);
        }
    }
}

static int sf_send(const uint8_t *f, uint32_t n)      /* hand lk_poll a request; 0 = the last one not gone yet */
{
    uint32_t i;
    if (lk_sf_n || lk_state != LK_UP)
        return 0;
    fm1_irq_off();
    for (i = 0; i < n; i++)
        lk_sf_req[i] = f[i];
    lk_sf_n = (uint8_t)n;
    fm1_irq_on();
    return 1;
}
static void sf_ask(uint32_t op, uint32_t v, uint32_t k)   /* FILES f (op 4) / NAMES n, k (op 5), unless one is out */
{
    uint8_t f[5] = {6u, (uint8_t)op, (uint8_t)(v & 0x7Fu), (uint8_t)((v >> 7) & 0x7Fu), (uint8_t)(k & 0x7Fu)};
    if (sf_asking && fm1_ms - sf_ask_ms < 250u)
        return;
    if (sf_send(f, op == 5u ? 5u : 4u)) {
        sf_asking = 1;
        sf_ask_ms = fm1_ms;
    }
}
static int sf_file(uint32_t f, sf_file_t *out)        /* file f, once the list has it */
{
    int got = 0;
    fm1_irq_off();
    if (f < sf_fgot) {
        *out = sf_files[f];
        got = 1;
    }
    fm1_irq_on();
    return got;
}
static int sf_file_of(uint32_t n, uint32_t *f)        /* the file sound n is in (of those we have) */
{
    uint32_t lo = 0, hi, m;
    int ok;
    fm1_irq_off();
    hi = sf_fgot;
    while (hi - lo > 1u) {                            /* the last whose first sound is n or before */
        m = (lo + hi) / 2u;
        if (sf_files[m].first <= n)
            lo = m;
        else
            hi = m;
    }
    ok = sf_fgot && sf_files[lo].first <= n && n < (uint32_t)sf_files[lo].first + sf_files[lo].count;
    fm1_irq_on();
    *f = lo;
    return ok;
}
static int sf_rec(uint32_t n, sf_rec_t *out)          /* sound n, all of it (0: not yet; its name is asked for) */
{
    uint32_t i, f;
    sf_file_t fi;
    int got = 0;
    if (!sf_file_of(n, &f) || !sf_file(f, &fi))
        return 0;                                     /* (the files come first: sf_poll) */
    fm1_irq_off();
    for (i = 0; i < SF_NC && !got; i++)
        if (sf_nc[i].ok && sf_nc[i].n == n) {
            out->id = sf_nc[i].id;
            str_cpy(out->name, sf_nc[i].name, sizeof out->name);
            got = 1;
        }
    fm1_irq_on();
    if (!got) {                                       /* (it and the next few of its file, in one frame) */
        uint32_t left = (uint32_t)fi.first + fi.count - n;
        sf_ask(5u, n, left < 4u ? left : 4u);
        return 0;
    }
    out->n = (uint16_t)n;
    out->file = (uint16_t)f;
    out->first = fi.first;
    out->count = fi.count;
    str_cpy(out->fname, fi.name, sizeof out->fname);
    return 1;
}

static uint32_t sf_total(void) { return lk_state == LK_UP && sf_tot_st == 1u ? sf_nfiles : 0u; }   /* the list's files */

static const char *sf_name(uint32_t f)                /* file f's name (0: not fetched yet) */
{
    static sf_file_t fi;
    return sf_file(f, &fi) ? fi.name : 0;
}

/* slot k holds a soundfont sound: its header's extension (0: not one) */
static const sf_ext_t *sf_slot_ext(uint32_t k)
{
    const sf_ext_t *x;
    if (k >= SMP_USER_SLOTS || !usr_nz[k])
        return 0;
    x = (const sf_ext_t *)(smp_user_xip(k) + SF_EXT_OFF);
    return x->magic == SF_EXT_MAGIC ? x : 0;
}
static int sf_slot_of(const track_t *t, uint32_t *k)  /* a track on SAMPLE playing a soundfont slot */
{
    uint32_t s;
    if (is_drum(t) || ENGINES[t->eng_req % NENGINES] != &ENG_SAMPLE)
        return 0;
    s = (uint32_t)t->p[P_E0];
    if (s < SMP_NSETS || s >= SMP_NALL || !sf_slot_ext(s - SMP_NSETS))
        return 0;
    *k = s - SMP_NSETS;
    return 1;
}
/* the soundfont sound the track plays: its record, when we have it and the server's list still has it there */
static int sf_loaded(const track_t *t, uint32_t *n, uint32_t *f)
{
    uint32_t k;
    sf_rec_t r;
    if (!sf_slot_of(t, &k) || sf_slot_ext(k)->entry >= sf_tot || !sf_total())
        return 0;
    if (!sf_rec(sf_slot_ext(k)->entry, &r) || r.id != sf_slot_ext(k)->id)
        return 0;
    *n = r.n;
    *f = r.file;
    return 1;
}
/* the track's soundfont sound and file: browsing (*n SF_NONE: the file's first, not known yet), else loaded */
static int sf_cur(const track_t *t, uint32_t *n, uint32_t *f)
{
    if (sf_b_on && t == &trk[sf_b_trk]) {
        *n = sf_b_n;
        *f = sf_b_file;
        return 1;
    }
    return sf_loaded(t, n, f);
}
static int sf_track_name(const track_t *t, char *b, uint32_t size)   /* the sound browsed to, or loaded */
{
    uint32_t k, i;
    const char *s = 0;
    sf_rec_t r;
    if (sf_b_on && t == &trk[sf_b_trk]) {
        if (sf_b_n != SF_NONE && sf_rec(sf_b_n, &r))
            s = r.name;
        else
            s = sf_name(sf_b_file);
    } else if (sf_slot_of(t, &k)) {
        s = sf_slot_ext(k)->name;
    } else {
        return 0;
    }
    if (!s)
        s = "...";
    for (i = 0; i + 1u < size && i < 20u && s[i]; i++)
        b[i] = s[i];
    b[i] = 0;
    return 1;
}
static int sf_pos(const track_t *t, uint32_t *f)      /* its file's place in the PRESETS list */
{
    uint32_t n;
    return sf_cur(t, &n, f);
}

#define SF_BAR_W 228                                  /* a row of the bar over the dials (te_msg_bar) */
static void sf_fit(char *s, uint32_t max)             /* to max characters and the bar's width */
{
    uint32_t n = str_len(s);
    if (n > max)
        s[n = max] = 0;
    while (n && (s[n - 1u] == ' ' || te_audiowide_w(s) > SF_BAR_W))
        s[--n] = 0;
}
/* the bar: "SGM" over "FILE 3/182", or "PIANO 1" over "SGM 1/280" (both rows: name TAB second, 23 characters) */
static void sf_say(void)
{
    char a[21], b[24], num[16];
    sf_rec_t r;
    if (!sf_b_byfile && sf_b_n != SF_NONE && sf_rec(sf_b_n, &r)) {
        str_cpy(a, r.name, sizeof a);
        sf_fit(a, 14u);
        fmt_int(num, (int32_t)(sf_b_n - r.first) + 1);
        str_cpy(num + str_len(num), "/", sizeof num - str_len(num));
        fmt_int(num + str_len(num), (int32_t)r.count);
        str_cpy(b, r.fname, sizeof b);
        while (b[0] && (str_len(b) + 1u + str_len(num) > 22u - str_len(a) ||
                        te_audiowide_w(b) + te_audiowide_w(" ") + te_audiowide_w(num) > SF_BAR_W))
            b[str_len(b) - 1u] = 0;                   /* (the file's name gives way to the number) */
        sf_fit(b, 22u);
        if (b[0])
            str_cpy(b + str_len(b), " ", sizeof b - str_len(b));
        str_cpy(b + str_len(b), num, sizeof b - str_len(b));
    } else {
        const char *fn = sf_name(sf_b_file);
        str_cpy(a, fn ? fn : "SOUNDFONT", sizeof a);
        sf_fit(a, 12u);
        str_cpy(b, "FILE ", sizeof b);
        fmt_int(b + 5, (int32_t)sf_b_file + 1);
        str_cpy(b + str_len(b), "/", sizeof b - str_len(b));
        fmt_int(b + str_len(b), (int32_t)sf_total());
    }
    ui_say(a, "\t");
    str_cpy(ui.msg + str_len(ui.msg), b, sizeof ui.msg - str_len(ui.msg));
}
static void sf_browse(uint32_t f, uint32_t n, int byfile)
{
    sf_b_on = 1;
    sf_b_trk = (uint8_t)trk_index(TSEL);
    sf_b_file = (uint16_t)f;
    sf_b_n = (uint16_t)n;
    sf_b_byfile = (uint8_t)byfile;
    sf_say();
    ui.force = 1;
}
static void sf_pick(uint32_t f)                       /* the PRESETS knob landed on file f: its first sound */
{
    sf_file_t fi;
    if (is_drum(TSEL) || trk_index(TSEL) >= SMP_USER_SLOTS)
        return;
    sf_in_trk = 0;                                    /* (a file, by any knob: the files again) */
    sf_browse(f, sf_file(f, &fi) ? fi.first : SF_NONE, 1);
}
static void sf_cancel(void) { sf_b_on = 0; }

static int sf_sel_on(void);
/* the preset browser (ui_studio.c pb_draw), SEL lit: the file's name, its sounds' first list number, how many, the
 * one shown (0: not on the sounds, or not known yet) */
static int sf_tree(uint32_t *base, uint32_t *count, uint32_t *cur, char *fname, uint32_t size)
{
    uint32_t n, f;
    sf_rec_t r;
    if (!sf_sel_on() || !sf_cur(TSEL, &n, &f) || n == SF_NONE || !sf_rec(n, &r) || !r.count)
        return 0;
    *base = r.first;
    *count = r.count;
    *cur = n - r.first;
    str_cpy(fname, r.fname, size);
    return 1;
}
static void sf_sound_name(uint32_t n, char *b, uint32_t size)   /* sound n's name ("...": asked for) */
{
    sf_rec_t r;
    str_cpy(b, sf_rec(n, &r) ? r.name : "...", size);
}

/* the selected track rests on a soundfont file or plays a soundfont (SEL flashes) */
static int sf_here(void)
{
    uint32_t k;
    if (is_drum(TSEL) || trk_index(TSEL) >= SMP_USER_SLOTS || !sf_total())
        return 0;
    return (sf_b_on && sf_b_trk == trk_index(TSEL)) || sf_slot_of(TSEL, &k);
}
static int sf_sel_on(void)
{
    if (sf_in_trk && (sf_in_trk != trk_index(TSEL) + 1u || !sf_here()))
        sf_in_trk = 0;                                /* (another track, or off the soundfonts: files again) */
    return sf_in_trk != 0;
}
static int sf_sel_state(void) { return sf_sel_on() ? 2 : sf_here() ? 1 : 0; }
static int sf_sel_tap(void)
{
    uint32_t n, f;
    if (!sf_here())
        return 0;
    if (sf_sel_on()) {                                /* lit: the sound shown loads (sf_poll), the knob stays */
        sf_go = 1;
        pb_open();
        return 1;
    }
    pb_open();                                        /* (the browser shows the file and its sounds) */
    sf_in_trk = (uint8_t)(trk_index(TSEL) + 1u);      /* flashing: the PRESETS knob onto the sounds in the file */
    if (sf_b_on) {
        sf_b_byfile = 0;
        sf_say();
    } else if (sf_loaded(TSEL, &n, &f)) {
        sf_browse(f, n, 0);                           /* (from the one playing) */
    } else {
        ui_message("\tSOUNDS");                       /* (its place not known yet: in a moment) */
    }
    ui.force = 1;
    return 1;
}
static int sf_home_tap(void)                          /* HOME while SEL is lit: back to the files, nothing loaded */
{
    uint32_t n, f;
    if (!sf_sel_on())
        return 0;
    sf_in_trk = 0;
    pb_open();                                        /* (the browser: the files again) */
    if (sf_b_on) {
        if (sf_loaded(TSEL, &n, &f) && f == sf_b_file)
            sf_b_on = 0;                              /* (one of this file plays: it shows, and the knob's place) */
        else {
            sf_b_byfile = 1;                          /* (the knob stays on this file) */
            sf_say();
        }
    }
    if (!sf_b_on)
        ui_message("\tFILES");
    ui.force = 1;
    return 1;
}
static void sf_step_sound(int32_t s)                  /* (every detent counts, as for the presets; it wraps) */
{
    uint32_t n, f;
    int32_t c, i;
    sf_rec_t r;
    if (!s || !sf_cur(TSEL, &n, &f) || n == SF_NONE || !sf_rec(n, &r) || !r.count)
        return;                                       /* (its place not known yet: asked for, the knob waits) */
    c = r.count;
    i = (int32_t)(n - r.first) + s % c;
    i = (i % c + c) % c;
    sf_browse(r.file, r.first + (uint32_t)i, 0);
}


/* the track to SAMPLE on slot k, as a sound of its own: no effects but some reverb, poly, the sample's own decay */
static void sf_apply(track_t *t, uint32_t k)
{
    static const uint8_t FX[4] = {0, 0, 0, 20};       /* DIST CHORUS DELAY REVERB */
    uint32_t e, i;
    int kbd_hold;
    for (e = 0; e < NENGINES && ENGINES[e] != &ENG_SAMPLE; e++)
        ;
    if (e == NENGINES || is_drum(t))
        return;
    fm1_irq_off();
    locks_restore(t);
    sound_change(t);                                  /* (what sounds fades out with the old sound) */
    kbd_hold = !t->p[P_AMODE] && t->p[P_AHOLD];
    arp_keep_req &= (uint8_t)~(1u << trk_index(t));
    panic_req |= (uint8_t)(1u << trk_index(t));
    t->eng_req = (uint8_t)e;
    t->user = 0;
    t->preset = 0;
    for (i = 0; i < P_E0; i++)
        if (!param_kept(i) && !(kbd_hold && i == P_AHOLD))
            t->p[i] = TP[i].def;
    for (i = 0; i < 8u; i++)
        t->p[P_E0 + i] = ENG_SAMPLE.edit[i].def;
    t->p[P_E0] = (int16_t)(SMP_NSETS + k);            /* SET: USR k + 1 */
    t->p[P_E3] = 1;                                   /* LOOP on: the soundfont's own loops */
    t->p[P_ATK] = 0;
    t->p[P_DEC] = 127;
    t->p[P_SUS] = 127;
    t->p[P_REL] = 40;
    t->p[P_ED_FLT] = 0;
    t->env_ovr_on = 0;
    t->env_ovr_atk = TP[P_ATK].def;
    t->env_ovr_rel = TP[P_REL].def;
    t->env_dest_on = 0;
    t->p[P_VOICE] = V_POLY;
    for (i = 0; i < 4u; i++) {
        t->p[P_DIST + i] = FX[i];
        t->p[P_AMODE + i] = TP[P_AMODE + i].def;
    }
    fm1_irq_on();
    if (t == TSEL)
        sync_reload = 1;
}

/* the popup: "TRANSFERRING" / name / "FROM MAGITRAC", a bar (pct < 0: none) and a line under it */
static void sf_popup(const char *name, int32_t pct, const char *note)
{
    char nm[21];
    uint32_t i;
    const uint16_t bg = RGB(8, 10, 28), edge = RGB(0, 200, 230);
    str_cpy(nm, name, sizeof nm);
    for (i = str_len(nm); i && text_w(&FONT_S, nm) > 204; )
        nm[--i] = 0;
    lcd_sync();
    cv_begin(220, 120, bg);
    cv_rect(0, 0, 220, 2, edge);
    cv_rect(0, 118, 220, 2, edge);
    cv_rect(0, 0, 2, 120, edge);
    cv_rect(218, 0, 2, 120, edge);
    cv_text((220 - text_w(&FONT_TINY, "TRANSFERRING")) / 2, 8, &FONT_TINY, "TRANSFERRING", RGB(170, 170, 190));
    cv_text((220 - text_w(&FONT_S, nm)) / 2, 28, &FONT_S, nm, RGB(255, 255, 255));
    cv_text((220 - text_w(&FONT_TINY, "FROM MAGITRAC")) / 2, 56, &FONT_TINY, "FROM MAGITRAC", RGB(170, 170, 190));
    if (pct >= 0) {
        cv_rect(16, 80, 188, 10, RGB(30, 34, 60));
        cv_rect(16, 80, (int32_t)(188 * (pct > 100 ? 100 : pct) / 100), 10, edge);
    }
    if (note && note[0])
        cv_text((220 - text_w(&FONT_TINY, note)) / 2, 96, &FONT_TINY, note, RGB(255, 200, 80));
    cv_blit(10, 60);
    lcd_sync();
}

static void sf_end(const char *msg)                   /* back to the screen, a message on it */
{
    sf_won[0] = sf_won[1] = 0;
    ui.force = 1;
    if (msg)
        ui_message(msg);
}
static int sf_up(void) { fm1_wdt_feed(); return lk_state == LK_UP; }

static int sf_get(uint32_t w, uint32_t base, uint32_t n)   /* buffer w waits for [base, base + n); GET sent */
{
    uint8_t f[7] = {6u, 2u, (uint8_t)(base & 0x7Fu), (uint8_t)((base >> 7) & 0x7Fu), (uint8_t)((base >> 14) & 0x7Fu),
                    (uint8_t)(n & 0x7Fu), (uint8_t)((n >> 7) & 0x7Fu)};
    fm1_irq_off();
    sf_wbase[w] = base;
    sf_wlen[w] = n;
    sf_wgot[w] = 0;
    sf_won[w] = 1;
    fm1_irq_on();
    while (!sf_send(f, 7u))
        if (!sf_up())
            return 0;
    return 1;
}
static int sf_got_all(uint32_t w)
{
    uint32_t pieces = (sf_wlen[w] + SF_CHUNK - 1u) / SF_CHUNK;
    uint64_t m;
    fm1_irq_off();
    m = sf_wgot[w];
    fm1_irq_on();
    return m == (pieces >= 64u ? ~0ull : (1ull << pieces) - 1u);
}

/* soundfont n into track ti's slot, and the track onto it */
static void sf_load(uint32_t ti, uint32_t n)
{
    track_t *t = &trk[ti];
    const uint32_t k = ti, slot = SMP_USER_OFF(k);
    uint32_t id = 0, len = 0, t0, ts, s, nsec, seen, took, conv;
    int ok;
    char nm[21], msg[24];
    sf_rec_t rec;
    const smp_user_hdr_t *h = (const smp_user_hdr_t *)sf_hdr;
    if (ti >= SMP_USER_SLOTS || is_drum(t) || !flash_ok || lk_state != LK_UP)
        return;
    for (t0 = fm1_ms; !sf_rec(n, &rec);)             /* its id: we have its record, or will in a moment */
        if (!sf_up() || fm1_ms - t0 > 1500u) {
            sf_end("SOUNDFONT: NO ANSWER");
            return;
        }
    id = rec.id;
    str_cpy(nm, rec.name, sizeof nm);
    if (sf_slot_ext(k) && sf_slot_ext(k)->id == id) {  /* the slot has it already */
        sf_apply(t, k);
        sf_end(0);
        return;
    }
    sf_popup(nm, -1, "");

    /* the server makes the image (converted, or from its cache) */
    seen = sf_st_seq;
    conv = 0;
    for (t0 = fm1_ms, ts = fm1_ms - 1000u;;) {
        uint32_t st = 0xFF, sn = 0, sl = 0;
        if (!sf_up()) {
            sf_end("SOUNDFONT: LINK LOST");
            return;
        }
        if (fm1_ms - ts >= 300u) {
            uint8_t f[9] = {6u, 1u, (uint8_t)(n & 0x7Fu), (uint8_t)((n >> 7) & 0x7Fu), (uint8_t)(id & 0x7Fu),
                            (uint8_t)((id >> 7) & 0x7Fu), (uint8_t)((id >> 14) & 0x7Fu),
                            (uint8_t)((id >> 21) & 0x7Fu), (uint8_t)(id >> 28)};
            if (sf_send(f, 9u))
                ts = fm1_ms;
        }
        fm1_irq_off();
        if (sf_st_seq != seen) {
            seen = sf_st_seq;
            st = sf_st_status;
            sn = sf_st_n;
            sl = sf_st_len;
        }
        fm1_irq_on();
        if (st != 0xFFu && sn == n) {
            if (st == 0u) {
                len = sl;
                break;
            }
            if (st == 1u && !conv) {                  /* (only when its card has no copy made already) */
                conv = 1;
                sf_popup(nm, -1, "CONVERTING");
            }
            if (st == 2u || st == 3u) {
                sf_end(st == 2u ? "SOUNDFONT: CAN'T CONVERT" : "SOUNDFONT: LIST CHANGED");
                return;
            }
        }
        if (fm1_ms - t0 > 30000u) {
            sf_end("SOUNDFONT: NO ANSWER");
            return;
        }
    }
    if (len <= SMP_USER_DATA || len > SMP_USER_SIZE) {
        sf_end("SOUNDFONT: BAD SIZE");
        return;
    }

    /* the slot out of use, its sectors erased (silent: flash) */
    nsec = (len + SF_SEC - 1u) / SF_SEC;
    sf_popup(nm, 0, "");
    usr_nz[k] = 0;
    for (s = 0; s < 16u; s++)
        usr_zone[k][s].n = 0;                         /* (a voice still on it ends instead of reading 0xFF) */
    for (s = 0; s < nsec; s++) {
        if (fl_erase4k_quiet(slot + s * SF_SEC, &took)) {
            smp_user_scan(k);
            sf_end("SOUNDFONT: ERASE FAILED");
            return;
        }
        fm1_wdt_feed();
    }

    /* the image, a sector at a time; the header (its first 512 bytes) kept back for the end */
    if (!sf_get(0, 0, len < SF_SEC ? len : SF_SEC)) {
        smp_user_scan(k);
        sf_end("SOUNDFONT: LINK LOST");
        return;
    }
    for (s = 0; s < nsec; s++) {
        uint32_t w = s & 1u, base = s * SF_SEC, cnt = len - base < SF_SEC ? len - base : SF_SEC, p, tries = 0;
        for (t0 = fm1_ms; !sf_got_all(w);) {
            if (!sf_up() || tries > 5u) {
                smp_user_scan(k);
                sf_end("SOUNDFONT: TRANSFER FAILED");
                return;
            }
            if (fm1_ms - t0 > 300u) {                 /* pieces lost: the sector again */
                uint8_t f[7] = {6u, 2u, (uint8_t)(base & 0x7Fu), (uint8_t)((base >> 7) & 0x7Fu),
                                (uint8_t)((base >> 14) & 0x7Fu), (uint8_t)(cnt & 0x7Fu), (uint8_t)((cnt >> 7) & 0x7Fu)};
                if (sf_send(f, 7u)) {
                    t0 = fm1_ms;
                    tries++;
                }
            }
        }
        if (s + 1u < nsec) {                          /* the next sector comes in while this one is written */
            uint32_t nb = base + SF_SEC;
            if (!sf_get(w ^ 1u, nb, len - nb < SF_SEC ? len - nb : SF_SEC)) {
                smp_user_scan(k);
                sf_end("SOUNDFONT: LINK LOST");
                return;
            }
        }
        for (p = 0; p < cnt; p += 256u) {
            uint32_t m = cnt - p < 256u ? cnt - p : 256u, i;
            if (base + p < SMP_USER_DATA) {
                for (i = 0; i < m; i++)
                    sf_hdr[base + p + i] = sf_buf[w][p + i];
                continue;
            }
            if (fl_write(slot + base + p, sf_buf[w] + p, m)) {
                smp_user_scan(k);
                sf_end("SOUNDFONT: WRITE FAILED");
                return;
            }
        }
        sf_won[w] = 0;
        sf_popup(nm, (int32_t)((s + 1u) * 100u / nsec), "");
    }

    /* checked (as editor.c ed_smp_end), then the header: the slot comes alive only now */
    fl_inval(slot, SMP_USER_SIZE);
    ok = h->magic == SMP_USER_MAGIC && h->version == 1u && h->nz && h->nz <= 16u &&
         h->data_len <= len - SMP_USER_DATA;
    for (s = 0; ok && s < h->nz; s++)
        ok = smp_zone_ok(&h->zone[s], h->data_len);
    if (!ok || st_crc32(smp_user_xip(k) + SMP_USER_DATA, h->data_len) != h->crc) {
        smp_user_scan(k);
        sf_end("SOUNDFONT: CHECK FAILED");
        return;
    }
    if (fl_write(slot, sf_hdr, SMP_USER_DATA)) {
        smp_user_scan(k);
        sf_end("SOUNDFONT: WRITE FAILED");
        return;
    }
    fl_inval(slot, SMP_USER_DATA);
    smp_user_scan(k);
    if (!usr_nz[k]) {
        sf_end("SOUNDFONT: SLOT INVALID");
        return;
    }
    sf_apply(t, k);
    str_cpy(msg, "T1 ", sizeof msg);
    msg[1] = (char)('1' + ti);
    str_cpy(msg + 3, nm, sizeof msg - 3u);
    sf_end(msg);
}

static void sf_poll(void)                             /* main loop (ui_input, after mg_poll) */
{
    int up = lk_state == LK_UP;
    uint32_t k;
    sf_rec_t r;
    sf_file_t fi;
    if (up != sf_was_up) {                            /* the link came / went: what the server has, afresh */
        uint32_t i;
        sf_was_up = (uint8_t)up;
        fm1_irq_off();
        for (i = 0; i < SF_NC; i++)
            sf_nc[i].ok = 0;
        sf_tot = sf_nfiles = sf_fgot = 0;
        sf_tot_st = 0;
        fm1_irq_on();
        sf_asking = 0;
        sf_b_on = 0;
        sf_tot_ms = fm1_ms - 1000u;
    }
    if (!up)
        return;
    if (sf_tot_st != 1u) {                            /* the files (the server lists its card at first ask) */
        if (fm1_ms - sf_tot_ms >= 500u) {
            sf_tot_ms = fm1_ms;
            sf_asking = 0;
            sf_ask(4u, 0u, 0u);
        }
        return;
    }
    if (sf_fgot < sf_nfiles && sf_fgot < SF_FMAX) {   /* the rest of them, a frame at a time, before anything else */
        sf_ask(4u, sf_fgot, 0u);
        return;
    }
    if (sf_b_on && (sf_b_file >= sf_nfiles || sf_b_trk != trk_index(TSEL)))
        sf_b_on = 0;                                  /* (the card's list shrank under it; another track) */
    for (k = 0; k < SMP_USER_SLOTS; k++)              /* the slots' sounds known: their file is the knob's place */
        if (sf_slot_ext(k) && sf_slot_ext(k)->entry < sf_tot && !sf_rec(sf_slot_ext(k)->entry, &r))
            break;
    if (sf_b_on && sf_b_n == SF_NONE && sf_file(sf_b_file, &fi)) {
        sf_b_n = fi.first;                            /* (the file's first sound: now it can load) */
        ui.force = 1;
    }
    if (sf_nc_new) {
        sf_nc_new = 0;
        if (sf_b_on)
            sf_say();
        if (!pb_on)
            ui.force = 1;                             /* (the browser redraws the lines that changed, no more) */
    }
    if (sf_go) {                                      /* SEL: load the sound shown */
        sf_go = 0;
        if (sf_b_on && sf_b_n != SF_NONE && sf_rec(sf_b_n, &r)) {
            uint32_t t = sf_b_trk;
            sf_load(t, sf_b_n);
            if (sf_slot_of(&trk[t], &k) && sf_slot_ext(k)->id == r.id)
                sf_b_on = 0;                          /* (loaded: the track shows it; failed: still on it) */
            pb_open();                                /* (the browser's 10 s from now, not from the SEL) */
        }
    }
}
#endif /* MG_SFONT */

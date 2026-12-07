/* SPDX-License-Identifier: GPL-3.0-only */
/* LIVE screens, 240 x 240, in a teenage-engineering-like style: black, four colours (one per
 * track and per knob: blue, green, yellow, orange), white for what you touch, red for recording,
 * big numbers, lowercase labels, four dials at the bottom that show what KNOB 1..4 do.
 * Screens: TRACKS (the performance view), DRUMS (GRID / KIT, pads that flash on each hit), the
 * LAYERS (a function button held: what the 16 white keys and the knobs do now), HOLD (a hold to
 * confirm: clear, save), REC (armed / free take). Every band is drawn into the canvas only when its
 * signature changed. */
#define DP_FIRST (MG_SEQ ? 0u : 1u)       /* (Magitrac build: no GRID, no sequencer: KIT and SOUND) */
static uint8_t drum_page = DP_FIRST, drum_lane, drum_cursor;   /* drum_page: 0 GRID, 1 KIT, 2 SOUND (2.7: a sound's TUNE, DECAY) */
static void trk_short_name(uint32_t c, char *b);
static void trk_name_n(uint32_t c, char *b, unsigned n);
UI_SMALL static int on_drum_page(void) { return !ui.home && cur_page()->scope == SC_DRUM; }

/* ---------------------------------------------------------------- style --- */
/* TE_G1 .. TE_G4: the greys (tiles, empty steps, labels, secondary text), gfx.c (2.7: on a theme's background) */
#define TE_RED RGB(255, 44, 52)          /* recording, erasing */
/* TE_COL, TE_MID, TE_DIM: the tracks' colours, gfx.c (2.7: a theme may set them) */
#define TE_DRUM TE_COL[3]

UI_SMALL static void te_disc(int32_t cx, int32_t cy, int32_t r, uint16_t c)     /* filled circle */
{
    int32_t y, x;
    for (y = -r; y <= r; y++)
        for (x = -r; x <= r; x++)
            if (x * x + y * y <= r * r + r)
                cv_pset(cx + x, cy + y, c);
}
/* a dial: a 270-degree ring (lit up to the value), a pointer; ratio 0..1000, -1 = a plain ring */
UI_SMALL static void te_dial(int32_t cx, int32_t cy, int32_t r, int32_t ratio, uint16_t c, uint16_t dim)
{
    int32_t i, end = ratio < 0 ? 768 : ratio * 768 / 1000;
    for (i = 0; i <= 768; i += 8) {
        uint32_t a = (uint32_t)(384 + i) & 1023u;
        int32_t co = SINE[(a + 256u) & 1023u], si = SINE[a], k;
        uint16_t col = ratio < 0 || i <= end ? c : dim;
        for (k = r - 2; k <= r; k++)
            cv_pset(cx + ((co * k) >> 15), cy + ((si * k) >> 15), col);
    }
    if (ratio >= 0) {
        uint32_t a = (uint32_t)(384 + end) & 1023u;
        int32_t co = SINE[(a + 256u) & 1023u], si = SINE[a];
        cv_line(cx, cy, cx + ((co * (r - 4)) >> 15), cy + ((si * (r - 4)) >> 15), C_WHITE);
        te_disc(cx, cy, 2, C_WHITE);
    }
}
UI_SMALL static void te_play_icon(int32_t x, int32_t y, int playing)
{
    int32_t i;
    if (playing)
        for (i = 0; i < 12; i++)
            cv_rect(x + i, y + i / 2, 1, 14 - i, C_WHITE);   /* a triangle */
    else
        cv_rect(x, y + 1, 12, 12, TE_G3);
}
UI_SMALL static uint32_t studio_hash(uint32_t h, const char *p)
{ while (*p) h = h * 31u + (uint8_t)*p++; return h; }
UI_SMALL static void te_lower(char *d, const char *s, uint32_t n)
{
    uint32_t i;
    for (i = 0; i + 1u < n && s[i]; i++)
        d[i] = s[i] >= 'A' && s[i] <= 'Z' ? (char)(s[i] + 32) : s[i];
    d[i] = 0;
}

/* Copyright (c) 2012 Brian J. Bonislawsky DBA Astigmatic (AOETI).
 * Typeface glyph data under SIL Open Font License 1.1; see LICENSES/OFL-Audiowide.txt.
 * Rasterized from the selected 80s display typeface for the FM-1 LCD. */
static const uint8_t aw_width[46] = {
    5, 13, 5, 11, 10, 11, 11, 10, 9, 10, 10, 12, 11, 10, 12, 11,
    10, 12, 12, 4, 10, 11, 10, 13, 12, 12, 11, 12, 12, 11, 10, 12,
    11, 14, 11, 11, 10, 8, 10, 9, 8, 3, 9, 3, 6, 6,
};
static const uint32_t aw_off[46] = {
    0, 50, 180, 230, 340, 440, 550, 660, 760, 850,
    950, 1050, 1170, 1280, 1380, 1500, 1610, 1710, 1830, 1950,
    1990, 2090, 2200, 2300, 2430, 2550, 2670, 2780, 2900, 3020,
    3130, 3230, 3350, 3460, 3600, 3710, 3820, 3920, 4000, 4100,
    4190, 4270, 4300, 4390, 4420, 4480,
};
static const uint32_t aw_pixels[142] = {
    0u, 2032u, 2143684400u, 4186885574u, 2083750287u, 4164912952u, 3325135971u, 419176384u,
    201428963u, 4234152961u, 4282378225u, 4261511271u, 4194173312u, 1744436288u, 3424224048u, 1744633728u,
    805699776u, 436092870u, 12591041u, 4261462041u, 4282368496u, 4267710471u, 4059979992u, 939327103u,
    2143338688u, 1616916528u, 806881219u, 4169539983u, 3891888992u, 3756259580u, 2140169229u, 4282368048u,
    150880003u, 4043279385u, 2174228865u, 2683961240u, 427925475u, 4267756569u, 3208635910u, 3235904510u,
    1071642113u, 2153781254u, 25198543u, 4159733702u, 207644166u, 1617299040u, 3355213703u, 4244609027u,
    7311345u, 2150631420u, 2141190141u, 2153782246u, 4185939992u, 100728607u, 4185921537u, 3206281601u,
    2551840655u, 4186019865u, 2174228991u, 2683928984u, 427923481u, 2576980377u, 2550268288u, 1612187137u,
    2153782270u, 4279769870u, 1670177208u, 923168967u, 410191712u, 403046784u, 1612187137u, 2155864054u,
    19929536u, 3457054963u, 1721459919u, 644952457u, 2174491105u, 2669263257u, 3649935481u, 2207783038u,
    267485592u, 427857929u, 2174228735u, 132185663u, 3859202264u, 453476301u, 3783274497u, 4164929030u,
    1617298016u, 637952099u, 4263479292u, 2145781344u, 1711697862u, 4167239196u, 1625553151u, 2550333567u,
    2281177856u, 670891839u, 4294717452u, 50380848u, 201523393u, 26745217u, 2551808408u, 427924504u,
    4286837505u, 2959477859u, 207673371u, 29374466u, 67147778u, 1662623334u, 2040215100u, 4041327363u,
    202137806u, 952504192u, 3759933377u, 3698445337u, 18883588u, 2157458430u, 520126480u, 34077182u,
    58835168u, 1880624135u, 4194172928u, 32382u, 0u, 0u, 0u, 0u,
    1054744u, 202116102u, 100795136u, 24673u, 4193804384u, 0u, 19391480u, 100867855u,
    2248278272u, 3221274625u, 588013956u, 274826764u, 817989128u, 562436288u,
};
static uint32_t te_audiowide_index(char ch)
{
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 'a' + 'A');
    switch (ch) {
    case ' ': return 0u;
    case '0': return 1u;
    case '1': return 2u;
    case '2': return 3u;
    case '3': return 4u;
    case '4': return 5u;
    case '5': return 6u;
    case '6': return 7u;
    case '7': return 8u;
    case '8': return 9u;
    case '9': return 10u;
    case 'A': return 11u;
    case 'B': return 12u;
    case 'C': return 13u;
    case 'D': return 14u;
    case 'E': return 15u;
    case 'F': return 16u;
    case 'G': return 17u;
    case 'H': return 18u;
    case 'I': return 19u;
    case 'J': return 20u;
    case 'K': return 21u;
    case 'L': return 22u;
    case 'M': return 23u;
    case 'N': return 24u;
    case 'O': return 25u;
    case 'P': return 26u;
    case 'Q': return 27u;
    case 'R': return 28u;
    case 'S': return 29u;
    case 'T': return 30u;
    case 'U': return 31u;
    case 'V': return 32u;
    case 'W': return 33u;
    case 'X': return 34u;
    case 'Y': return 35u;
    case 'Z': return 36u;
    case '-': return 37u;
    case '_': return 38u;
    case '/': return 39u;
    case '+': return 40u;
    case '.': return 41u;
    case '?': return 42u;
    case ':': return 43u;
    case '(': return 44u;
    case ')': return 45u;
    default: return 42u;
    }
}
static int32_t te_audiowide_w(const char *s)
{
    int32_t w = 0;
    for (; *s; s++) w += aw_width[te_audiowide_index(*s)] * 2;
    return w;
}
/* (Magitrac build) ... drawn only between x0 and x1 (a glyph across either edge: the part inside), for a name
 * that scrolls through a window; returns the pen, as te_arcade_l */
static int32_t te_arcade_clip(int32_t x, int32_t y, const char *s, uint16_t c, int32_t x0, int32_t x1)
{
    int32_t pen = x;
    for (; *s; s++) {
        uint32_t gi = te_audiowide_index(*s), w = aw_width[gi], row, col;
        if (pen < x1 && pen + (int32_t)w * 2 > x0)
            for (row = 0; row < 10u; row++)
                for (col = 0; col < w; col++) {
                    uint32_t pi = aw_off[gi] + row * w + col;
                    uint32_t wi = pi >> 5, shift = 24u - (((pi >> 3) & 3u) * 8u);
                    uint8_t v = (uint8_t)(aw_pixels[wi] >> shift);
                    if ((v >> (7u - (pi & 7u))) & 1u) {
                        int32_t a = pen + (int32_t)col * 2, e = a + 2;
                        if (a < x0) a = x0;
                        if (e > x1) e = x1;
                        if (a < e) cv_rect(a, y + (int32_t)row * 2, e - a, 2, c);
                    }
                }
        pen += (int32_t)w * 2;
    }
    return pen;
}
static int32_t te_arcade_l(int32_t x, int32_t y, const char *s, uint16_t c)
{
    return te_arcade_clip(x, y, s, c, 0, 240);   /* (a canvas is never wider: no clip but its own) */
}
static void te_text_c(int32_t cx, int32_t y, const char *s, uint16_t c)   /* centred on cx */
{
    cv_text(cx - text_w(&FONT_TINY, s) / 2, y, &FONT_TINY, s, c);
}
/* a message over the dial strip: a white bar. (Magitrac build) "LEFT" TAB "RIGHT" (say_prog): two rows in the track
 * names' font, the first left-justified, the second right-justified; TAB "TEXT" (a leading TAB): one row in that
 * font, centred (SET MIDI CHN; it must fit, 228 px) */
UI_SMALL static void te_msg_bar(int32_t y0)
{
    const char *tab = ui.msg;
    while (*tab && *tab != '\t')
        tab++;
    if (ui.msg[0] == '\t') {
        cv_rect(0, 10, 240, 32, C_WHITE);
        te_arcade_l((240 - te_audiowide_w(ui.msg + 1)) / 2, 16, ui.msg + 1, C_BLACK);
    } else if (*tab) {
        char l[sizeof ui.msg];
        str_cpy(l, ui.msg, (uint32_t)(tab - ui.msg) + 1u);
        cv_rect(0, 1, 240, 54, C_WHITE);
        te_arcade_l(6, 5, l, C_BLACK);
        te_arcade_l(234 - te_audiowide_w(tab + 1), 31, tab + 1, C_BLACK);
    } else {
        cv_rect(0, 10, 240, 32, C_WHITE);
        cv_text((240 - text_w(&FONT_TINY, ui.msg)) / 2, 18, &FONT_TINY, ui.msg, C_BLACK);
    }
    cv_blit(0, (uint32_t)y0);
}
/* the dial strip: KNOB 1..4, label + value under each (a dial with no label: an empty column); a
 * message replaces it */
UI_SMALL static void te_dials(int32_t y0, const char *const lab[4], const char *const val[4], const int32_t ratio[4],
                     uint32_t sig, uint32_t *cache)
{
    uint32_t k;
    sig = studio_hash(sig, ui.msg_t ? ui.msg : "");
    for (k = 0; k < 4u; k++) {
        sig = studio_hash(sig * 7u + (uint32_t)ratio[k] + (ui.hot_t && ui.hot_col == k) * 5003u, lab[k]);
        sig = studio_hash(sig, val[k]);
    }
    if (!ui.force && sig == *cache)
        return;
    *cache = sig;
    cv_begin(240, ui.msg_t ? 240u - (uint32_t)y0 : 40u, C_BLACK);
    if (ui.msg_t) {                                     /* a message: a white bar */
        te_msg_bar(y0);
        return;
    }
    for (k = 0; k < 4u; k++) {
        int32_t cx = 30 + 60 * (int32_t)k;
        if (!lab[k][0])
            continue;
        te_dial(cx, 12, 11, ratio[k], TE_COL[k], TE_DIM[k]);
        te_text_c(cx, 24, lab[k], RGB(0, 245, 255));
    }
    cv_blit(0, (uint32_t)y0);
    cv_begin(240, 16, C_BLACK);                         /* the values: white while turned */
    for (k = 0; k < 4u; k++)
        te_text_c(30 + 60 * (int32_t)k, 0, val[k], ui.hot_t && ui.hot_col == k ? C_WHITE : TE_G4);
    cv_blit(0, (uint32_t)y0 + 40u);
}
/* MIX has five tracks.  Its fifth (drum) level is deliberately compact so all
 * five level dials remain visible together. */
UI_SMALL static void te_dials5(int32_t y0, const char *const lab[5], const char *const val[5], const int32_t ratio[5],
                      uint32_t sig, uint32_t *cache)
{
    uint32_t k;
    sig = studio_hash(sig, ui.msg_t ? ui.msg : "");
    for (k = 0; k < 5u; k++) {
        sig = studio_hash(sig * 7u + (uint32_t)ratio[k] + (ui.hot_t && ui.hot_col == k) * 5003u, lab[k]);
        sig = studio_hash(sig, val[k]);
    }
    if (!ui.force && sig == *cache)
        return;
    *cache = sig;
    cv_begin(240, ui.msg_t ? 240u - (uint32_t)y0 : 40u, C_BLACK);
    if (ui.msg_t) {
        te_msg_bar(y0);
        return;
    }
    for (k = 0; k < 5u; k++) {
        int32_t cx = 24 + 48 * (int32_t)k;
        uint16_t c = k < 4u ? TE_COL[k] : TE_DRUM;
        uint16_t d = k < 4u ? TE_DIM[k] : TE_DIM[3];
        te_dial(cx, 12, 10, ratio[k], c, d);
        te_text_c(cx, 24, lab[k], RGB(0, 245, 255));
    }
    cv_blit(0, (uint32_t)y0);
    cv_begin(240, 16, C_BLACK);
    for (k = 0; k < 5u; k++)
        te_text_c(24 + 48 * (int32_t)k, 0, val[k], ui.hot_t && ui.hot_col == k ? C_WHITE : TE_G4);
    cv_blit(0, (uint32_t)y0 + 40u);
}

UI_SMALL static void studio_open(uint32_t scope)
{
    uint32_t i;
    if (scope == SC_SONG && rec_wait)
        rec_wait = 0;                                   /* (an arm does not follow into the song page) */
    for (i = 0; i < NPAGES; i++) if (PAGES[i].scope == scope) {
        ui.page = (uint8_t)i; ui.home = 0; song.seq_mode = 0; ui.force = 1;
        ui.msg_t = 0; ui.entry_open = 0; return;
    }
}
/* LIVE: REC, on any page. One record arm, on the selected track (it follows ALGORITHM). No
 * click (seq.c): playing, recording starts at once; stopped, REC arms and the first note
 * starts the loop (or, in an empty project, a free take that REC closes: seq.c ft_close).
 * REC again stops recording / cancels the arm (playback continues). */
UI_SMALL static void rec_toggle(void)
{
    if (ft_owns_press())
        return;
    if (song.playing && arrangement_enabled) {
        ui_message("STOP THE SONG FIRST");
        return;
    }
    if (song.rec || rec_wait) {
        song.rec = 0;
        rec_wait = 0;
        ui_message("REC OFF");
        return;
    }
    arrangement_enabled = 0;
    if (song.playing)
        rec_begin();                    /* playing: record now */
    else
        rec_wait = 1;                   /* stopped: the first note starts it */
}

/* the loop position of track t: "bar.beat" in its pattern (1.1 .. ) */
UI_SMALL static void loop_pos(const track_t *t, char *b)
{
    uint32_t len = (uint32_t)clamp(t->p[P_SLEN], 1, NSTEP), s = t->seq_idx % len, k;
    fmt_int(b, (int32_t)(s / 16u + 1u));
    k = str_len(b);
    b[k] = '.';
    b[k + 1] = (char)('1' + (s % 16u) / 4u);
    b[k + 2] = 0;
}

UI_SMALL static int32_t batt_level(void);
UI_SMALL static int32_t batt_shown(void);
/* (Magitrac build) draw_head's 3-bar battery at double size, in the tracks header's corner where the selected
 * track and its step length were: the sequencing is Magitrac's, the battery is what's worth seeing on stage */
/* (Magitrac build) the charge as a percentage, from the battery's voltage (the FM-1 has no fuel gauge), through a
 * Li-ion resting-voltage curve, in 5 % steps.  ADC ch3 counts 6.96 mV of cell each: measured 2026-12-05 (the USB
 * query F0 7D 4D 47 02 F7 returns the raw reading) as 601 with the cell charged full on USB, taken as 4.18 V.  The
 * first guess, half the cell against 3.3 V, read 7 % low (a full cell showed 60 %).  The bars' 531 / 561 / 591 are
 * then 3.69 / 3.90 / 4.11 V.  -1 before the first reading */
#define MG_BATT_FS_MV 7115
UI_SMALL static int32_t batt_pct(void)
{
    static const uint16_t MV[11] = {3400, 3680, 3740, 3770, 3790, 3820, 3870, 3920, 3980, 4060, 4200};   /* 0, 10 .. 100 % */
    int32_t mv = song.batt_raw * MG_BATT_FS_MV / 1023, i;
    if (song.batt_raw <= 0)
        return -1;
    for (i = 0; i < 11; i++)
        if (mv < MV[i])
            return i ? ((i - 1) * 10 + (mv - MV[i - 1]) * 10 / (MV[i] - MV[i - 1]) + 2) / 5 * 5 : 0;
    return 100;
}
static uint8_t batt_chg;                            /* (Magitrac build) plugged in, from the voltage (batt_chg_add) */
#if MG_BATTLOG
/* (Magitrac build) the battery's last 2 minutes, a slot a second, for the USB query F0 7D 4D 47 02 01 F7 (editor.c,
 * tools/fm1_batt.py log): plugged into a computer the cell reads what the charger makes of it, and this keeps what it
 * read just before.  A slot: the mean of that second's readings (x4), the lowest and the highest, and what USB and the
 * link were doing (bl_f: 1 a computer has us, 2 USB suspended, 4 USB running, 8 the link up, 16 the burner on, 32 the
 * voltage says plugged in) */
#define BL_N 120u
static uint32_t bl_v[BL_N];                         /* mean x4 [11:0], lowest [21:12], highest [31:22] */
static uint8_t bl_f[BL_N];
static uint32_t bl_w;                               /* slots written */
static uint32_t bl_sum, bl_cnt, bl_lo = 1023u, bl_hi, bl_t;
static uint8_t burn_on;                             /* the battery burner (below) */
static void bl_add(int32_t b, uint32_t now)         /* (main loop) every battery reading */
{
    uint32_t i;
    if (!bl_t)
        bl_t = now ? now : 1u;
    bl_sum += (uint32_t)b;
    bl_cnt++;
    if ((uint32_t)b < bl_lo)
        bl_lo = (uint32_t)b;
    if ((uint32_t)b > bl_hi)
        bl_hi = (uint32_t)b;
    if (now - bl_t < 1000u)
        return;
    i = bl_w % BL_N;
    bl_v[i] = (((bl_sum * 4u + bl_cnt / 2u) / bl_cnt) & 0xFFFu) | (bl_lo & 0x3FFu) << 12 | (bl_hi & 0x3FFu) << 22;
    bl_f[i] = (uint8_t)((usb.config ? 1u : 0u) | (usb.suspended ? 2u : 0u) | (usb.up ? 4u : 0u) | (LK_SHOWN ? 8u : 0u) |
                        (burn_on ? 16u : 0u) | (batt_chg ? 32u : 0u));
    bl_w++;
    bl_t += 1000u;
    if (now - bl_t >= 1000u)                        /* a stall: start afresh, not a slot a pass */
        bl_t = now;
    bl_sum = bl_cnt = bl_hi = 0;
    bl_lo = 1023u;
}
/* the reply: frames of up to 20 slots, oldest first: F0 7D 4D 47 02 01 frame frames count, then 7 bytes a slot (mean x4,
 * lowest, highest: each as 2 7-bit groups, low first; the flags), F7 */
static void bl_send(void)
{
    uint8_t r[10u + 20u * 7u];
    uint32_t n = bl_w < BL_N ? bl_w : BL_N, first = bl_w - n, frames = n ? (n + 19u) / 20u : 1u, k, j, c, v, p;
    for (k = 0; k < frames; k++) {
        c = n - k * 20u < 20u ? n - k * 20u : 20u;
        p = 0;
        r[p++] = 0xF0u, r[p++] = 0x7Du, r[p++] = 0x4Du, r[p++] = 0x47u, r[p++] = 0x02u, r[p++] = 0x01u;
        r[p++] = (uint8_t)k, r[p++] = (uint8_t)frames, r[p++] = (uint8_t)c;
        for (j = 0; j < c; j++) {
            uint32_t s = (first + k * 20u + j) % BL_N;
            v = bl_v[s];
            r[p++] = (uint8_t)(v & 0x7Fu), r[p++] = (uint8_t)((v >> 7) & 0x1Fu);
            r[p++] = (uint8_t)((v >> 12) & 0x7Fu), r[p++] = (uint8_t)((v >> 19) & 0x07u);
            r[p++] = (uint8_t)((v >> 22) & 0x7Fu), r[p++] = (uint8_t)((v >> 29) & 0x07u);
            r[p++] = (uint8_t)(bl_f[s] & 0x7Fu);
        }
        r[p++] = 0xF7u;
        if (ota_wire_send(r, p))
            return;
    }
}

/* (Magitrac build) the battery burner, to run the cell down for the meter (tools/fm1_batt.py burn / stop): every key
 * and button lit, the screen redrawn without a pause (the LCD's SPI and DMA kept busy), and 2 ms of multiplying a
 * main-loop pass (both cores spin at 360 MHz anyway: the work adds what its switching costs).  In RAM only: a restart
 * ends it.  A slice a pass, so USB, the panel and the watchdog all keep their turns; and it ends at any button or key,
 * any SysEx from a computer that isn't the battery's (the installer's first word: an update gets the whole loop), an
 * update request, the cell at 3.50 V, or 8 hours */
#define BURN_MIN_RAW 503u                           /* 3.50 V at MG_BATT_FS_MV */
#define BURN_MAX_MS (8u * 3600u * 1000u)
static uint32_t burn_t0;
static uint32_t burn_buf[128];
static volatile uint32_t burn_sink;
static void burn_stop(void)
{
    if (!burn_on)
        return;
    burn_on = 0;
    fm1_led_all = 0;
    ui.force = 1;
}
static void burn_start(void)
{
    burn_on = 1;
    burn_t0 = fm1_ms;
    fm1_led_all = 1;
    ui.force = 1;
}
static void burn_poll(void)                         /* (main loop) */
{
    uint32_t t, x, i;
    if (!burn_on)
        return;
    if (fm1_in.buttons || fm1_in.notes || (song.batt_raw > 0 && (uint32_t)song.batt_raw < BURN_MIN_RAW) ||
        fm1_ms - burn_t0 >= BURN_MAX_MS) {
        burn_stop();
        return;
    }
    ui.force = 1;
    t = fm1_ms;
    x = burn_sink;
    do {
        for (i = 0; i < 128u; i++) {
            x = x * 1664525u + 1013904223u;
            burn_buf[i] ^= x;
            x += burn_buf[(i * 37u) & 127u];
        }
    } while (fm1_ms - t < 2u);
    burn_sink = x;
}
#endif

/* (Magitrac build) plugged in or not, from the voltage: the FM-1 has no line that says so.  At 4.19 V and up only a
 * charger is holding the cell (full and on its own it reads ~4.14 V under the FM-1's load): plugged in.  Below that, a
 * charger's current lifts the reading (~45 mV the moment it is plugged in, then a slow climb: switched on while
 * charging, only the climb) and it falls back when it is pulled.  So each second the level is set against the level
 * 10 s before, each the mean of 10 s of readings (one second's mean wanders ~1 mV): up 1 mV or more, plugged in; down
 * as much, not; between (the same), as it was.  A computer on USB says so outright.  Shown as a bolt by the battery
 * (CHG_SHOWN); the bars are just the level */
#define CHG_FULL_MV 4190u
#define CHG_STEP 5                                  /* 1 mV in 1/32 counts (6.955 mV a count at MG_BATT_FS_MV) */
#define CHG_N 20u
#define CHG_SHOWN (batt_chg || (usb.config && !usb.suspended))
static int32_t chg_hist[CHG_N];                     /* a second's mean in 1/32 counts, the newest at (chg_n - 1) % CHG_N */
static uint32_t chg_n, chg_sum, chg_cnt, chg_t;
static void batt_chg_add(int32_t b, uint32_t now)   /* (main loop) every battery reading */
{
    int32_t m, d;
    if (!chg_t)
        chg_t = now ? now : 1u;
    chg_sum += (uint32_t)b;
    chg_cnt++;
    if (now - chg_t < 1000u)
        return;
    m = (int32_t)(chg_sum / chg_cnt * 32u + ((chg_sum % chg_cnt) * 32u + chg_cnt / 2u) / chg_cnt);
    chg_sum = chg_cnt = 0;
    chg_t += 1000u;
    if (now - chg_t >= 1000u)
        chg_t = now;
    chg_hist[chg_n % CHG_N] = m;
    chg_n++;
    if ((uint32_t)m * MG_BATT_FS_MV / (1023u * 32u) >= CHG_FULL_MV) {
        batt_chg = 1;
    } else if (chg_n >= CHG_N) {
        uint32_t k;
        d = 0;                                      /* 10 x (the last 10 s's mean - the 10 s before's) */
        for (k = 0; k < 10u; k++)
            d += chg_hist[(chg_n - 1u - k) % CHG_N] - chg_hist[(chg_n - 11u - k) % CHG_N];
        if (d >= 10 * CHG_STEP)
            batt_chg = 1;
        else if (d <= -10 * CHG_STEP)
            batt_chg = 0;
    }
}
/* a lightning bolt, 6 x 9 cells of s pixels, edged in black: it sits on the battery, over the bars */
UI_SMALL static void batt_bolt(int32_t x, int32_t y, int32_t s, uint16_t col)
{
    static const uint8_t BOLT[9] = {0x03, 0x06, 0x0C, 0x18, 0x3F, 0x06, 0x0C, 0x18, 0x30};
    static const int8_t OX[5] = {-1, 1, 0, 0, 0}, OY[5] = {0, 0, -1, 1, 0};
    int32_t r, c, o;
    for (o = 0; o < 5; o++)
        for (r = 0; r < 9; r++)
            for (c = 0; c < 6; c++)
                if ((BOLT[r] >> (5 - c)) & 1u)
                    cv_rect(x + c * s + OX[o], y + r * s + OY[o], s, s, o < 4 ? C_BLACK : col);
}

UI_SMALL static void te_battery(int32_t bx, int32_t y)
{
    int32_t lvl = batt_shown(), k, pct = batt_pct();
    char b[8];
    cv_rect(bx, y, 34, 2, C_GRAY);
    cv_rect(bx, y + 16, 34, 2, C_GRAY);
    cv_rect(bx, y, 2, 18, C_GRAY);
    cv_rect(bx + 32, y, 2, 18, C_GRAY);
    cv_rect(bx + 34, y + 4, 4, 10, C_GRAY);
    for (k = 0; k < lvl; k++)
        cv_rect(bx + 4 + k * 10, y + 4, 6, 10, lvl == 1 && batt_level() <= 1 ? C_WHITE : C_HI);
    if (CHG_SHOWN)
        batt_bolt(bx + 11, y, 2, RGB(255, 238, 0));     /* on the battery */
    b[0] = 0;
    if (pct >= 0) {
        fmt_int(b, pct);
        str_cpy(b + str_len(b), "%", sizeof b - str_len(b));
    }
    if (b[0])                                           /* right-aligned to the icon, about its height */
        cv_text(bx - 6 - text_w(&FONT_S, b), y - 2, &FONT_S, b, C_WHITE);
}

/* (Magitrac build) the tracks screen's header: BPM, LINK / BURN, the battery, no taller than they are (the rows
 * follow it up; the 10 rows given back go below them, above the dials) */
#define TE_HEAD_TRACKS 30u
#define TE_ROW_H 30u                                   /* a track's row (five of them, then the dials) */
#define TE_NAME_X 50                                   /* where a row's name starts (after its MIDI channel) */
#define TE_NOTE_MS 100u          /* a note on in: the yellow line before its channel's number, this long */
#define TE_NOTE_X 6              /* (2 px clear of the selected row's bar, x 0..3, and of a 2-digit number's ink, x 10..) */
#define TE_NOTE_Y 5u             /* (the number's ink rows) */
#define TE_NOTE_W 2u
#define TE_NOTE_H 20u
#define TE_NOTE_COL RGB(255, 255, 0)
#define TE_DIALS_Y 184u

/* the header of the live screens: BPM, transport, the loop position, the beat lights, REC */
UI_SMALL 
static void te_header(const char *title, uint16_t tc, uint32_t *cache)
{
    char b[12];
    uint32_t beat = clk_beat, k, playing = song.playing;
    uint32_t sig = studio_hash((uint32_t)song.g[G_BPM] * 7u + playing * 3u + (song.rec != 0) * 1999u +
                               (playing ? beat * 131u + TSEL->seq_idx * 7919u : 0u) + (uint32_t)song.g[G_CLOCK] * 77u +
                               arrangement_enabled * 5u + (ui.bpm_t != 0) * 104729u + song.solo * 37u, title);
    if (str_eq(title, "tracks"))
        sig = sig * 31u + (uint32_t)batt_shown() * 7777u + (uint32_t)CHG_SHOWN * 99991u +
              (uint32_t)(batt_pct() + 1) * 104723u + (uint32_t)LK_SHOWN * 15485863u;
    sig = sig * 31u + tc;
    if (!ui.force && sig == *cache)
        return;
    *cache = sig;
    if (str_eq(title, "tracks")) {
        cv_begin(240, TE_HEAD_TRACKS, C_BLACK);
        fmt_int(b, song.g[G_BPM]);                      /* the battery's size and level: ink rows 9..23, as its % */
        cv_text(4, 6, &FONT_S, b, ui.bpm_t ? C_WHITE : TE_G4);
        cv_text(4 + text_w(&FONT_S, b) + 4, 12, &FONT_TINY, "BPM", RGB(255, 238, 0));   /* on the digits' baseline */
        if (LK_SHOWN)                                   /* (Magitrac build) the server's MIDI on the USB-C link */
            cv_text(92, 12, &FONT_TINY, "LINK", RGB(0, 220, 232));   /* (on the digits' baseline too) */
#if MG_BATTLOG
        if (burn_on)                                    /* (the burner redraws every pass: no signature needed) */
            cv_text(92, 1, &FONT_TINY, "BURN", RGB(255, 60, 40));
#endif
        te_battery(200, 8);                            /* (no PLAY / STOP: the FM-1's play button flashes) */
        cv_rect(0, TE_HEAD_TRACKS - 1u, 240, 1, TE_G1);
        cv_blit(0, 0);
        return;
    }
    cv_begin(240, 40, C_BLACK);
    fmt_int(b, song.g[G_BPM]);
    cv_text(4, 4, &FONT_L, b, ui.bpm_t ? C_WHITE : TE_G4);
    cv_text(4 + text_w(&FONT_L, b) + 4, 20, &FONT_TINY, "bpm", TE_G3);
    te_play_icon(104, 6, (int)playing);
    if (playing) {                                     /* bar.beat in the selected track's loop */
        loop_pos(TSEL, b);
        cv_text(122, 5, &FONT_TINY, b, C_WHITE);
    } else {
        cv_text(122, 5, &FONT_TINY, arrangement_enabled ? "song" : "loop", TE_G3);
    }
    for (k = 0; k < 4u; k++)                           /* the four beats of the bar */
        cv_rect(104 + (int32_t)k * 9, 26, 7, 7, playing && beat % 4u == k ? (k ? C_WHITE : TE_RED) : TE_G2);
    if (song.rec) {
        te_disc(224, 12, 8, TE_RED);
        cv_text(176, 4, &FONT_TINY, "rec", TE_RED);
        if (song.g[G_CLOCK] != 0)                       /* the click is on */
            cv_text(168, 22, &FONT_TINY, "click", TE_G3);
    } else {
        cv_text(240 - text_w(&FONT_TINY, title) - 4, 5, &FONT_TINY, title, tc);
        if (song.solo)
            cv_text(236 - text_w(&FONT_TINY, "solo"), 22, &FONT_TINY, "solo", C_WHITE);
    }
    cv_rect(0, 39, 240, 1, TE_G1);
    cv_blit(0, 0);
}
/* --------------------------------------------------------------- TRACKS --- */
/* swing, MPC style: "62%" */
UI_SMALL static void swing_str(char *b, int32_t v)            /* 0 straight .. 100 the most (params.c F_SWING) */
{
    fmt_int(b, clamp(v, 0, 100));
}

/* (Magitrac build) the selected track's name, when too long for its row: still for 1 s, then it scrolls left until
 * its end shows, holds there 1 s, jumps back to its start and goes again.  Only its strip is redrawn as it moves
 * (a 196 x 20 blit at each pixel step, NM_PX_S a second).  Unselected, a long name is cut at a whole letter. */
#define NM_HOLD_MS 1000u
#define NM_PX_S 40u
static uint32_t nm_key, nm_t0;                     /* the name scrolling (its track + text) and when it arrived */
static int32_t nm_shown = -1;                      /* where it was drawn */

UI_SMALL static int32_t nm_offset(uint32_t key, int32_t over)   /* over: the pixels past its window (> 0) */
{
    uint32_t scroll = (uint32_t)over * 1000u / NM_PX_S, t;
    if (key != nm_key) {
        nm_key = key;
        nm_t0 = fm1_ms;
    }
    t = (fm1_ms - nm_t0) % (NM_HOLD_MS * 2u + scroll);
    if (t < NM_HOLD_MS)
        return 0;
    t -= NM_HOLD_MS;
    return t >= scroll ? over : (int32_t)(t * NM_PX_S / 1000u);
}

UI_SMALL 
static void studio_tracks_draw(void)
{
    /* (Magitrac build: no sequencer, so no steps, loop range or STEP knob) all five tracks, a 30 px row each: its MIDI
     * channel (seq.c TRK_CH, knob 1 sets it; "-" = OFF) with a yellow line before it for TE_NOTE_MS after a note on
     * comes in on that channel, the name (scrolling when selected and too long) and REC / SOLO / MUTE at its right end */
    static uint32_t head, rows[NTRK], footer;
    static uint8_t lit_shown[NTRK];
    uint32_t i, scrolling = 0;
    te_header("tracks", TE_G3, &head);
    for (i = 0; i < NTRK; i++) {
        track_t *t = &trk[i];
        char b[24];
        uint32_t selected = song.sel == i, y = TE_HEAD_TRACKS + i * TE_ROW_H;
        uint32_t rh = i + 1u < NTRK ? TE_ROW_H : TE_DIALS_Y - y;      /* (the last: down to the dials) */
        uint32_t level = i == TRK_DRUM ? song.g[G_DRLVL] : t->p[P_LEVEL];
        uint32_t silent = trk_silent(t) || !level, rec = (song.rec >> i) & 1u;
        uint32_t solo = (song.solo >> i) & 1u, h, ch = (uint32_t)song.g[TRK_CH[i]] & 31u;
        uint16_t col = TE_COL[i < 4u ? i : 3u];
        const char *st = rec ? "REC" : solo ? "SOLO" : silent ? "MUTE" : 0;
        int32_t end = st ? 236 - text_w(&FONT_TINY, st) - 6 : 232;      /* the name's right edge */
        int32_t room = end - TE_NAME_X - (t->user ? 22 : 0), off;     /* (a saved copy: its red dot after it) */
        if (i == TRK_DRUM) {
            str_cpy(b, DRUM_KIT_NAMES[drum_kit()], sizeof b);
        } else {
            trk_name_n(i, b, sizeof b);                 /* (Magitrac build) all of it: a long one scrolls */
        }
        uint32_t lit = ch >= 1u && ch <= 16u && fm1_ms - midi_note_ms[ch - 1u] < TE_NOTE_MS;
        off = selected && te_audiowide_w(b) > room ? nm_offset(studio_hash(i + 1u, b), te_audiowide_w(b) - room) : -1;
        scrolling |= off >= 0;
        h = studio_hash(selected + silent * 997u + rec * 1999u + solo * 4999u + ui_loud_active(t) * 104729u +
                        (t->user != 0) * 8191u + ch * 131071u, b);
        if (!ui.force && h == rows[i]) {
            if (lit != lit_shown[i]) {                  /* a note came in / its line is done: just the line */
                lit_shown[i] = (uint8_t)lit;
                cv_begin(TE_NOTE_W, TE_NOTE_H, lit ? TE_NOTE_COL : selected ? RGB(0, 101, 126) : C_BLACK);
                cv_blit(TE_NOTE_X, y + TE_NOTE_Y);
            }
            if (off >= 0 && off != nm_shown) {          /* only the name moved: just its strip */
                nm_shown = off;
                cv_begin((uint32_t)room, 20, RGB(0, 101, 126));
                te_arcade_clip(-off, 0, b, RGB(0, 245, 255), 0, room);
                cv_blit((uint32_t)TE_NAME_X, y + 5u);
            }
            continue;
        }
        rows[i] = h;
        cv_begin(240, rh, C_BLACK);
        if (selected) {
            cv_rect(0, 0, 240, (int32_t)rh, RGB(0, 101, 126));
            cv_rect(0, 0, 4, (int32_t)rh, RGB(0, 220, 232));
        }
        {                                               /* the channel, its ink right-aligned at x 37 */
            char n[4] = "-";
            if (ch >= 1u && ch <= 16u)
                fmt_int(n, (int32_t)ch);
            cv_text(40 - text_w(&FONT_L, n), 1, &FONT_L, n, selected ? RGB(0, 220, 232) : col);   /* (ink 5..24) */
        }
        lit_shown[i] = (uint8_t)lit;
        if (lit)
            cv_rect(TE_NOTE_X, TE_NOTE_Y, TE_NOTE_W, TE_NOTE_H, TE_NOTE_COL);
        if (off >= 0) {                                 /* scrolling: through its window, the dot at its end */
            nm_shown = off;
            te_arcade_clip(TE_NAME_X - off, 5, b, RGB(0, 245, 255), TE_NAME_X, TE_NAME_X + room);
            if (t->user)
                te_disc(TE_NAME_X + room + 7, 15, 3, RGB(255, 0, 0));
        } else {
            while (b[0] && te_audiowide_w(b) > room) b[str_len(b) - 1u] = 0;
            {
                int32_t name_end = te_arcade_l(TE_NAME_X, 5, b, RGB(0, 245, 255));
                if (t->user)
                    te_disc(name_end + 7, 15, 3, RGB(255, 0, 0)); /* same size as the yellow LOUD dot */
            }
        }
        if (ui_loud_active(t)) te_disc(TE_NAME_X - 6, 15, 3, RGB(255, 255, 0));
        if (st)
            cv_text(236 - text_w(&FONT_TINY, st), 8, &FONT_TINY, st, rec ? TE_RED : solo ? C_WHITE : TE_G3);
        cv_rect(0, TE_ROW_H - 1, 240, 1, RGB(27, 41, 70));
        cv_blit(0, y);
    }
    if (!scrolling)
        nm_key = 0;                                     /* selected again later: still for its first second */
    {   /* KNOB 1 the MIDI channel, 2 level, 4 pan of the selected track (3: nothing; Magitrac build, 1 was swing) */
        track_t *t = TSEL;
        static char v[4][8];
        static const char *const lab[4] = {"CHAN", "LEVEL", "", "PAN"};
        uint32_t chv = (uint32_t)song.g[TRK_CH[song.sel % NTRK]] & 31u;
        const char *val[4] = {v[0], v[1], v[2], v[3]};
        int32_t ratio[4];
        uint32_t lvl = is_drum(t) ? song.g[G_DRLVL] : t->p[P_LEVEL];
        if (chv >= 1u && chv <= 16u)
            fmt_int(v[0], (int32_t)chv);
        else
            str_cpy(v[0], "OFF", sizeof v[0]);
        fmt_int(v[1], t->p[P_MUTE] ? 0 : (int32_t)lvl * 100 / 127);
        fmt_int(v[3], t->p[P_PAN]);
        ratio[0] = (int32_t)chv * 1000 / 16;
        ratio[1] = t->p[P_MUTE] ? 0 : (int32_t)lvl * 1000 / 127;
        ratio[2] = 0;
        ratio[3] = (t->p[P_PAN] + 64) * 1000 / 127;
        te_dials(TE_DIALS_Y, lab, val, ratio, song.sel, &footer);
    }
}
/* ------------------------------------------------------- PRESET BROWSER --- */
/* (Magitrac build, the owner's design 2026-12-06) PRESETS or ALGORITHM turned on HOME / TRACKS shows a tree table in
 * place of the message bar: 2 levels for a sound (its engine, or FAVOURITES / USER, on the top line; that run's sounds
 * under it), 3 for a soundfont (SOUNDFONTS; its files under it; SEL lit: the file, indented, and its sounds under
 * that), DRUM KITS and the kits on the drum track. The selected entry lit (a long name scrolls, as on TRACKS), the
 * list scrolled to keep it in view. Gone after PB_IDLE_MS untouched, on SELECT, HOME, a knob 1..4 or another screen */
#define PB_IDLE_MS 10000u
#define PB_HEAD 32u                                    /* the top line (its name in the track names' arcade font) */
#define PB_ROW 22u                                     /* a line under it (FONT_S: ink 3..17 from the pen, at y 1) */
#define PB_W 235u                                      /* the lines' width; the scrollbar's 5 px to the right */
#define PB_LX(level) (8 + ((int32_t)(level) - 1) * 12)  /* a level's tree line; its names PB_NX px right of it */
#define PB_NX 14                                       /* (16 letters of FONT_S fit a third-level line: ELECTRIC PIANO 1) */
#define PB_SEL_BG RGB(0, 101, 126)                     /* (TRACKS' selected row) */
#define PB_SEL_BAR RGB(0, 220, 232)
#define PB_SEL_TXT RGB(255, 255, 255)
static int vis_shown(void);
static uint8_t pb_on, pb_was;
static uint32_t pb_ms;
static void pb_open(void)
{
    if (!pb_on)
        ui.force = 1;
    pb_on = 1;
    pb_ms = fm1_ms;
}
UI_SMALL static void pb_close(void)
{
    if (pb_on) {
        pb_on = 0;
        ui.msg_t = 0;                                  /* (the bar's words were the browser's) */
    }
}
UI_SMALL static int pb_shown(void)
{
    if (pb_on && (fm1_ms - pb_ms >= PB_IDLE_MS || ui.menu || vis_shown() ||
                  !(ui.home || cur_page()->scope == SC_TRK)))
        pb_close();
    return pb_on;
}

typedef struct {
    char top[24], mid[24];                             /* the top line; a soundfont file's line under it ("": none) */
    uint32_t base, count, cur, mode;                   /* mode: 0 the PRESETS list, 1 kits, 2 a file's sounds */
} pb_view_t;
UI_SMALL static void pb_view(pb_view_t *v)
{
    uint32_t st[RUN_MAX], total, cur, end, ns, j, g = 0;
    uint8_t kind[RUN_MAX];
    v->mid[0] = 0;
    v->base = v->count = v->cur = v->mode = 0;
    if (is_drum(TSEL)) {
        str_cpy(v->top, "DRUM KITS", sizeof v->top);
        v->count = DRUM_KITS;
        v->cur = (uint32_t)TDRUM->p[P_E0] % DRUM_KITS;
        v->mode = 1;
        return;
    }
#if MG_SFONT
    if (sf_tree(&v->base, &v->count, &v->cur, v->mid, sizeof v->mid)) {
        str_cpy(v->top, "SOUNDFONTS", sizeof v->top);
        v->mode = 2;
        return;
    }
#endif
    cur = preset_pos(&total);
    ns = total ? preset_runs(st, kind, &end) : 0u;
    if (!ns) {
        str_cpy(v->top, "PRESETS", sizeof v->top);
        return;
    }
    for (j = 0; j < ns; j++)
        if (st[j] <= cur)
            g = j;
    str_cpy(v->top, run_title(kind[g]), sizeof v->top);
    v->base = st[g];
    v->count = (g + 1u < ns ? st[g + 1u] : end) - st[g];
    v->cur = cur - st[g] < v->count ? cur - st[g] : 0u;
}
UI_SMALL static void pb_item(const pb_view_t *v, uint32_t i, char *nm, uint32_t size, int *user)
{
    *user = 0;
    if (v->mode == 1)
        str_cpy(nm, DRUM_KIT_NAMES[i % DRUM_KITS], size);
#if MG_SFONT
    else if (v->mode == 2)
        sf_sound_name(v->base + i, nm, size);
#endif
    else
        preset_name(v->base + i, nm, size, user);
}
/* a line of the tree at level (1, 2): its branch off the line above (the last: an elbow), the name; lit when sel (a
 * name too long for it scrolls, as on TRACKS; unlit, it is cut at a whole letter). stub: lines hang under this one */
UI_SMALL static void pb_line(uint32_t y, uint32_t level, const char *nm, int sel, int last, int user, uint16_t col,
                             int stub, uint32_t key, uint32_t *cache)
{
    int32_t lx = PB_LX(level), nx = lx + PB_NX, room = (int32_t)PB_W - 2 - nx - (user ? 12 : 0), off = -1;
    int32_t w = text_w(&FONT_S, nm);
    char b[24];
    uint32_t h;
    if (sel && w > room)
        off = nm_offset(key, w - room);
    h = studio_hash(level * 7u + (uint32_t)sel * 31u + (uint32_t)last * 131u + (uint32_t)user * 997u +
                    (uint32_t)(off + 1) * 7919u + col * 3u + (uint32_t)stub * 65537u, nm);
    if (!ui.force && h == *cache)
        return;
    *cache = h;
    cv_begin(PB_W, PB_ROW, C_BLACK);
    if (sel)
        cv_rect(nx - 4, 0, (int32_t)PB_W - (nx - 4), PB_ROW, PB_SEL_BG);
    if (off >= 0) {                                    /* through its window */
        cv_text(nx - off, 1, &FONT_S, nm, PB_SEL_TXT);
        cv_rect(0, 0, nx - 4, PB_ROW, C_BLACK);
        cv_rect(nx - 4, 0, 4, PB_ROW, PB_SEL_BG);
        cv_rect(nx + room, 0, (int32_t)PB_W - (nx + room), PB_ROW, PB_SEL_BG);
        w = room;
    } else {
        str_cpy(b, nm, sizeof b);
        while (b[0] && text_w(&FONT_S, b) > room)
            b[str_len(b) - 1u] = 0;
        w = cv_text(nx, 1, &FONT_S, b, sel ? PB_SEL_TXT : col) - nx;
    }
    if (sel)
        cv_rect(nx - 4, 0, 3, PB_ROW, PB_SEL_BAR);
    cv_rect(lx, 0, 2, last ? (int32_t)PB_ROW / 2 + 1 : (int32_t)PB_ROW, TE_G2);   /* the branch */
    cv_rect(lx, (int32_t)PB_ROW / 2 - 1, 10, 2, TE_G2);
    if (stub)                                          /* (the next level's line starts under the name) */
        cv_rect(PB_LX(level + 1u), 19, 2, 3, TE_G2);
    if (user)                                          /* a saved copy: its red dot, as on TRACKS */
        te_disc(nx + w + 6, 10, 3, RGB(255, 0, 0));
    cv_blit(0, y);
}
UI_SMALL static void pb_draw(void)
{
    static uint32_t head, rows[11], bar;
    pb_view_t v;
    char nm[24];
    uint32_t i, y0, nrows, first, lvl;
    int user;
    uint16_t tc = is_drum(TSEL) ? TE_DRUM : TE_COL[song.sel < 4u ? song.sel : 3u];
    pb_was = 1;
    pb_view(&v);
    {                                                  /* the top line: the run */
        uint32_t h = studio_hash(tc, v.top);
        if (ui.force || h != head) {
            head = h;
            str_cpy(nm, v.top, sizeof nm);
            while (nm[0] && te_audiowide_w(nm) > 230)
                nm[str_len(nm) - 1u] = 0;
            cv_begin(240, PB_HEAD, C_BLACK);
            te_arcade_l(6, 5, nm, tc);
            cv_rect(PB_LX(1), 27, 2, 5, TE_G2);         /* (the trunk, down to the first level) */
            cv_blit(0, 0);
        }
    }
    y0 = PB_HEAD;
    lvl = 1;
    if (v.mid[0]) {                                    /* SOUNDFONTS > the file > its sounds */
        pb_line(y0, 1, v.mid, 0, 1, 0, C_WHITE, 1, 0, &rows[10]);
        y0 += PB_ROW;
        lvl = 2;
    }
    nrows = (240u - y0) / PB_ROW;
    first = v.cur > 3u ? v.cur - 3u : 0u;
    if (v.count <= nrows)
        first = 0;
    else if (first > v.count - nrows)
        first = v.count - nrows;
    for (i = 0; i < nrows; i++) {
        uint32_t li = first + i, y = y0 + i * PB_ROW;
        if (li >= v.count) {                           /* (past the run's end: black) */
            if (ui.force || rows[i] != 1u) {
                rows[i] = 1u;
                cv_begin(PB_W, PB_ROW, C_BLACK);
                cv_blit(0, y);
            }
            continue;
        }
        pb_item(&v, li, nm, sizeof nm, &user);
        pb_line(y, lvl, nm, li == v.cur, li + 1u == v.count, user, TE_G4, 0, studio_hash(v.base * 131u + li + 1u, nm),
                &rows[i]);
    }
    {                                                  /* the scrollbar: where the lines shown are in the run */
        uint32_t hgt = 240u - y0, th = hgt, ty = 0, h;
        if (v.count > nrows) {
            th = hgt * nrows / v.count;
            if (th < 10u)
                th = 10u;
            ty = (hgt - th) * first / (v.count - nrows);
        }
        h = (y0 * 7u + th) * 1009u + ty + 1u;
        if (ui.force || h != bar) {
            bar = h;
            cv_begin(240u - PB_W, hgt, C_BLACK);
            if (v.count > nrows) {
                cv_rect(2, 0, 2, (int32_t)hgt, TE_G1);
                cv_rect(1, (int32_t)ty, 4, (int32_t)th, TE_G3);
            }
            cv_blit(PB_W, y0);
        }
    }
}

/* ---------------------------------------------------------------- DRUMS --- */
static const char *const LV_NAME[4] = {"norm", "ghost", "soft", "hard"};
UI_SMALL static uint32_t lvl_rank(uint32_t lvl);                 /* (below) ghost 0, soft 1, norm 2, hard 3 */
UI_SMALL static uint16_t lvl_col(uint32_t lvl)                   /* a hit's colour by its level */
{
    return lvl == LV_GHOST ? TE_DIM[3] : lvl == LV_SOFT ? TE_MID[3] : lvl == LV_HARD ? C_WHITE : TE_DRUM;
}
static uint16_t pad_lit[DRUM_LANES];                   /* pads and key LEDs: frames left lit */
static uint8_t key_lit[27];                             /* menu NOTES, a synth track: frames its key stays lit */
static uint8_t key_lit_trk = 0xFF;                      /* (the track key_lit is for) */
UI_SMALL static void pads_tick(void)                             /* once a frame: the hits since the last one */
{
    uint32_t i, hits, n[NPART][4], k, w;
    fm1_irq_off();
    hits = drums.hits;
    drums.hits = 0;
    for (i = 0; i < NPART; i++)
        for (w = 0; w < 4u; w++) {
            n[i][w] = note_hits[i][w];
            note_hits[i][w] = 0;
        }
    fm1_irq_on();
    for (i = 0; i < DRUM_LANES; i++) {
        if ((hits >> i) & 1u) pad_lit[i] = 6;
        else if (pad_lit[i]) pad_lit[i]--;
    }
    /* a synth track: each note it started lights its key 6 frames (~0.1 s), so a short sequencer note
     * (a 1/16 at GATE 50 %: 60..80 ms) is seen even when it ends between two frames */
    if (song.sel != key_lit_trk) {
        memset(key_lit, 0, sizeof key_lit);
        key_lit_trk = song.sel;
    }
    for (k = 0; k < 27u; k++)
        if (key_lit[k])
            key_lit[k]--;
    if (song.sel < NPART && (n[song.sel][0] | n[song.sel][1] | n[song.sel][2] | n[song.sel][3]))
        for (k = 0; k < 27u; k++) {
            uint32_t note = kb_map(TSEL, k);
            if (note < 128u && (n[song.sel][note >> 5] >> (note & 31u)) & 1u)
                key_lit[k] = 6;
        }
}

UI_SMALL static void drum_screen_draw(void)
{
    static uint32_t head, title_sig, body_sig, footer;
    uint32_t i, j, len = (uint32_t)clamp(TDRUM->p[P_SLEN], 1, 64), kit = drum_kit(), sig, bank;
    if (drum_cursor >= len) drum_cursor = (uint8_t)(len - 1u);
    bank = drum_cursor / 16u;
    {
        char st[16], nm[9];
        const char *style = DRUM_KIT_STYLES[kit];
        if (kit >= DRUM_SYN) {                          /* SYN1..4: the name you gave it (editor DRUM SYNTH) */
            memcpy(nm, dsu_kit(kit - DRUM_SYN)->name, 8);
            nm[8] = 0;
            if (nm[0])
                style = nm;
        }
        te_lower(st, style, sizeof st);
        st[12] = 0;
        te_header(st, TE_DRUM, &head);
    }
    sig = kit * 131u + drum_page * 7u + drum_lane * 977u + bank * 31u + len + (uint32_t)drum_tweaked(kit) * 7919u;   /* title band */
    if (ui.force || sig != title_sig) {
        char b[8];
        title_sig = sig;
        cv_begin(240, 44, C_BLACK);
        cv_rect(2, 4, 34, 34, TE_DRUM);
        fmt_int(b, (int32_t)kit + 1);
        cv_text(19 - text_w(&FONT_TINY, b) / 2, 13, &FONT_TINY, b, C_BLACK);
        cv_text(44, 6, &FONT_L, DRUM_KIT_NAMES[kit], C_WHITE);
        if (MG_SEQ)
            cv_text(194, 1, &FONT_TINY, "grid", drum_page == 0 ? C_WHITE : TE_G3);
        cv_text(194, 15, &FONT_TINY, "kit", drum_page == 1 ? C_WHITE : TE_G3);
        cv_text(194, 29, &FONT_TINY, "sound", drum_page == 2 ? C_WHITE : TE_G3);
        cv_rect(188, 5 + (int32_t)drum_page * 14, 3, 9, TE_DRUM);
        cv_blit(0, 40);
    }
    sig = drum_page + drum_lane * 7u + drum_cursor * 101u + song.playing * 71u + len * 3u;
    for (i = 0; i < DRUM_LANES; i++) sig = sig * 5u + (uint32_t)(drum_tune[i] + 8) * 9u + (uint32_t)(drum_dec[i] + 4) + drum_body[kit][i] * 17u;
    if (song.playing) sig = sig * 31u + TDRUM->seq_idx;
    for (i = 0; i < DRUM_LANES; i++) sig = sig * 3u + (pad_lit[i] != 0);
    for (i = 0; i < len; i++) {
        const dstep_t *s = &TDRUM->dstep[i];
        sig = sig * 31u + dstep_mask(s);
        sig = sig * 31u + s->lvl[0] + s->lvl[1] * 7u + s->lvl[2] * 49u + s->lvl[3] * 343u;
        sig = sig * 31u + s->rat[0] + s->rat[1] * 7u + s->rat[2] * 49u + s->rat[3] * 343u;
    }
    if (ui.force || sig != body_sig) {
        body_sig = sig;
        cv_begin(240, 100, C_BLACK);
        if (MG_SEQ && !drum_page) {                    /* GRID: the 16 lanes x 16 steps of this bank */
            for (i = 0; i < DRUM_LANES; i++) {
                int32_t y = (int32_t)i * 6 + 2;
                cv_rect(2, y, 6, 5, pad_lit[i] ? C_WHITE : i == drum_lane ? TE_DRUM : TE_G2);
                for (j = 0; j < 16u; j++) {
                    uint32_t p = bank * 16u + j;
                    const dstep_t *s = &TDRUM->dstep[p < NSTEP ? p : 0];
                    uint16_t c;
                    if (p >= len) continue;
                    c = dstep_has(s, i) ? lvl_col(dstep_lvl(s, i)) : i == drum_lane ? TE_G2 : TE_G1;
                    if (song.playing && p == TDRUM->seq_idx && c == TE_G1) c = TE_G2;
                    cv_rect(12 + (int32_t)j * 14, y, 12, 5, c);
                    if (dstep_has(s, i) && dstep_rat(s, i)) {   /* a ratchet: a notch per extra hit */
                        uint32_t r;
                        for (r = 0; r < dstep_rat(s, i); r++)
                            cv_rect(13 + (int32_t)j * 14 + (int32_t)r * 3, y + 2, 2, 1, C_BLACK);
                    }
                    if (p == drum_cursor && i == drum_lane) {
                        cv_rect(11 + (int32_t)j * 14, y - 1, 14, 1, C_WHITE);
                        cv_rect(11 + (int32_t)j * 14, y + 5, 14, 1, C_WHITE);
                    }
                }
            }
        } else {                                       /* KIT: 16 pads, lit on each hit; SOUND (2.7): the one KNOB 1 picks
                                                        * framed, a tuned or shortened / lengthened one marked */
            for (i = 0; i < DRUM_LANES; i++) {
                int32_t x = 2 + (int32_t)(i % 4u) * 60, y = (int32_t)(i / 4u) * 25;
                cv_rect(x, y, 56, 23, pad_lit[i] ? TE_DRUM : TE_G1);
                if (drum_page == 2u && i == drum_lane) {
                    cv_rect(x, y, 56, 1, C_WHITE), cv_rect(x, y + 22, 56, 1, C_WHITE);
                    cv_rect(x, y, 1, 23, C_WHITE), cv_rect(x + 55, y, 1, 23, C_WHITE);
                }
                if (drum_page == 2u && (drum_tune[i] || drum_dec[i] || drum_body[kit][i]))
                    cv_rect(x + 3, y + 3, 4, 4, TE_DRUM);
                te_text_c(x + 28, y + 4, LANE_SHORT[i], pad_lit[i] ? C_BLACK : i == drum_lane ? C_WHITE : TE_G3);
            }
        }
        cv_blit(0, 84);
    }
    {
        static char v[4][12];
        const char *val[4] = {v[0], v[1], v[2], v[3]};
        static const char *const LG[4] = {"sound", "step", "hit", "level"}, *const LK[4] = {"kit", "lock", "reverb", "pan"},
                                 *const LS[4] = {"sound", "tune", "decay", "body"};
        int32_t ratio[4];
        if (MG_SEQ && !drum_page) {
            const dstep_t *s = &TDRUM->dstep[drum_cursor];
            str_cpy(v[0], LANE_SHORT[drum_lane], 8);
            fmt_int(v[1], drum_cursor + 1);
            str_cpy(v[2], dstep_has(s, drum_lane) ? "on" : "--", 4);
            str_cpy(v[3], dstep_has(s, drum_lane) ? LV_NAME[dstep_lvl(s, drum_lane)] : "--", 8);
            ratio[0] = (int32_t)drum_lane * 1000 / (DRUM_LANES - 1);
            ratio[1] = (int32_t)drum_cursor * 1000 / (int32_t)(len > 1u ? len - 1u : 1u);
            ratio[2] = v[2][0] == 'o' ? 1000 : 0;
            ratio[3] = dstep_has(s, drum_lane) ? (int32_t)lvl_rank(dstep_lvl(s, drum_lane)) * 333 : 0;   /* ghost left ..
                                                                     * hard right (2.5: it followed the stored order) */
            te_dials(184, LG, val, ratio, 1u, &footer);
        } else if (drum_page == 2u) {                  /* SOUND (2.7): the sound, its TUNE and DECAY, the drums' level */
            str_cpy(v[0], LANE_SHORT[drum_lane], 8);
            fmt_int(v[1], drum_tune[drum_lane]);
            if (drum_tune[drum_lane] > 0) { v[1][0] = '+'; fmt_int(v[1] + 1, drum_tune[drum_lane]); }
            fmt_int(v[2], drum_dec[drum_lane]);
            if (drum_dec[drum_lane] > 0) { v[2][0] = '+'; fmt_int(v[2] + 1, drum_dec[drum_lane]); }
            fmt_int(v[3], drum_body[kit][drum_lane]);
            ratio[0] = (int32_t)drum_lane * 1000 / (DRUM_LANES - 1);
            ratio[1] = (drum_tune[drum_lane] - DRUM_TUNE_MIN) * 1000 / (DRUM_TUNE_MAX - DRUM_TUNE_MIN);
            ratio[2] = (drum_dec[drum_lane] - DRUM_DEC_MIN) * 1000 / (DRUM_DEC_MAX - DRUM_DEC_MIN);
            ratio[3] = (drum_body[kit][drum_lane] + 4) * 1000 / 8;
            te_dials(184, LS, val, ratio, 3u, &footer);
        } else {
            fmt_int(v[0], (int32_t)kit + 1);
            str_cpy(v[1], drum_kit_lock() ? "on" : "off", sizeof v[1]);
            fmt_int(v[2], song.g[G_DRREV] * 100 / 127);
            fmt_int(v[3], TDRUM->p[P_PAN]);
            ratio[0] = (int32_t)kit * 1000 / (int32_t)(DRUM_KITS - 1u);
            ratio[1] = drum_kit_lock() ? 1000 : 0;
            ratio[2] = song.g[G_DRREV] * 1000 / 127;
            ratio[3] = (TDRUM->p[P_PAN] + 64) * 1000 / 127;
            te_dials(184, LK, val, ratio, 2u, &footer);
        }
    }
}

/* the level order of the knobs: ghost < soft < norm < hard */
static const uint8_t LV_UP[4] = {LV_GHOST, LV_SOFT, LV_NORM, LV_HARD};
UI_SMALL static uint32_t lvl_rank(uint32_t lvl) { return lvl == LV_GHOST ? 0u : lvl == LV_SOFT ? 1u : lvl == LV_NORM ? 2u : 3u; }

/* the GRID page shown, no layer held: its keys are steps (seq.c kb_grid) */
UI_SMALL static int grid_keys_on(void) { return MG_SEQ && on_drum_page() && !drum_page && song.sel == TRK_DRUM && !ui.menu; }
/* a key down on the GRID page: the white keys are the 16 steps of this page of steps for the sound of
 * KNOB 1 — an empty one is set (NORM, the sound heard), a set one cleared; the first four black keys
 * pick the page (steps 1-16, 17-32, 33-48, 49-64), as in the SEQ layer. The cursor follows */
UI_SMALL static void grid_key(uint32_t k)
{
    static const int8_t PG[12] = {-1, 0, -1, 1, -1, 2, -1, -1, 3, -1, -1, -1};
    uint32_t len = trk_len(TDRUM), idx;
    int32_t w = punch_key(k);
    dstep_t *st;
    if (w < 0) {
        if (k < 12u && PG[k] >= 0 && (uint32_t)PG[k] * 16u < len) {
            idx = (uint32_t)PG[k] * 16u + drum_cursor % 16u;
            drum_cursor = (uint8_t)(idx < len ? idx : len - 1u);
            ui.force = 1;
        }
        return;
    }
    idx = drum_cursor / 16u * 16u + (uint32_t)w;
    if (idx >= len)
        return;
    drum_cursor = (uint8_t)idx;
    if (song.playing && arrangement_enabled) {
        ui_message("STOP THE SONG FIRST");
        return;
    }
    undo_mark(TDRUM, ui.step_sess ? ui.step_sess : (ui.step_sess = (undo_sess += 4u) | 3u));
    st = &TDRUM->dstep[idx];
    fm1_irq_off();
    if (dstep_has(st, drum_lane)) {
        dstep_clr(st, drum_lane);
        if (!dstep_mask(st)) {                          /* an empty step keeps no lock, no nudge, no condition */
            lock_del(TDRUM, idx, P_COUNT);
            TDRUM->micro[idx] = 0;
            step_fill_set(TDRUM, idx, FC_NORM);
        }
    } else {
        dstep_set(st, drum_lane, LV_NORM, 0);
        if (drum_kit_lock()) drum_step_kit_set(idx, drum_lane, drum_kit());
        TDRUM->seq_active = 1;
    }
    fm1_irq_on();
    if (dstep_has(st, drum_lane))
        audition_lane(drum_lane);
    sync_reload = 1;
}

UI_SMALL static void drum_screen_input(uint32_t pressed, uint32_t home, uint32_t notes)
{
    uint32_t k, b, kit;
    int32_t s;
    if (song.sel != TRK_DRUM || home == 1u) {
        go_home();
        return;
    }
    kit = (uint32_t)TDRUM->p[P_E0];
    for (k = 0; k < NB; k++) if ((pressed >> panel.btn[k]) & 1u) {
        b = k;
        if (b == B_PLAY) {
            if (ft_owns_press()) ;
            else if (!song.playing && arrangement_enabled && !arr_valid(&arrangement, arrangement_ready())) ui_message("EMPTY SECTION: REC");
            else transport_req = song.playing ? 2 : 1;
        } else if (b == B_SEQ || b == B_EDIT) {
            drum_page = (uint8_t)(drum_page < 2u ? drum_page + 1u : DP_FIRST);   /* GRID -> KIT -> SOUND (2.7) */
            ui.msg_t = 0;
            ui.force = 1;
        } else if (b == B_SAVE && !MG_SONG) {
            open_family(FAM_SAVE);                        /* (Magitrac build: no song) */
        } else if (b == B_SAVE) {
            studio_open(SC_SONG);
            return;
        }
    }
    panel_enc(EN_ALGO);                                 /* (Magitrac build: the engine knob; the drums have none. The
                                                         * grid -> kit -> sound pages: EDIT / SEQ tapped) */
    if (drum_page == 2u && notes) {                    /* SOUND (2.7): the key played picks its sound (it is heard
                                                        * as the keys always play it) */
        for (k = 0; k < 32u; k++)
            if ((notes >> k) & 1u) {
                drum_lane = (uint8_t)lane_of_key(k);
                ui.force = 1;
            }
    }
    if ((s = panel_enc(EN_SELECT)) && !ft_on) {         /* (Magitrac build) SELECT: the track (was ALGORITHM) */
        track_select((uint32_t)clamp((int32_t)song.sel + s, 0, 3));
        if (song.sel != TRK_DRUM) {
            go_home();
            return;
        }
    }
    if ((s = panel_enc(EN_PRESET))) TDRUM->p[P_E0] = (int16_t)clamp(TDRUM->p[P_E0] + s, 0, DRUM_KITS - 1);
    for (k = 0; k < 4u; k++) if ((s = panel_enc(EN_K1 + k))) {
        ui.hot_col = (uint8_t)k;
        ui.hot_t = 40;
        if (MG_SEQ && !drum_page) {
            dstep_t *st = &TDRUM->dstep[drum_cursor];
            if (k == 0) {                              /* the sound: heard */
                uint8_t l = (uint8_t)clamp(drum_lane + s, 0, DRUM_LANES - 1);
                if (l != drum_lane) audition_lane(l);
                drum_lane = l;
            }
            if (k == 1) {                              /* the step: what it holds, heard */
                uint8_t c = (uint8_t)clamp(drum_cursor + s, 0, TDRUM->p[P_SLEN] - 1);
                if (c != drum_cursor) audition_step(&TDRUM->dstep[c]);
                drum_cursor = c;
            }
            if (k >= 2) {
                if (song.playing && arrangement_enabled) { ui_message("STOP THE SONG FIRST"); continue; }
                undo_mark(TDRUM, ui.step_sess ? ui.step_sess : (ui.step_sess = (undo_sess += 4u) | 3u));
                fm1_irq_off();
                if (k == 2) {
                    if (s > 0) {
                        dstep_set(st, drum_lane, LV_NORM, 0);
                        if (drum_kit_lock()) drum_step_kit_set(drum_cursor, drum_lane, drum_kit());
                    }
                    else dstep_clr(st, drum_lane);
                } else if (dstep_has(st, drum_lane)) {
                    uint32_t r = (uint32_t)clamp((int32_t)lvl_rank(dstep_lvl(st, drum_lane)) + (s > 0 ? 1 : -1), 0, 3);
                    dstep_set(st, drum_lane, LV_UP[r], dstep_rat(st, drum_lane));
                }
                fm1_irq_on();
                sync_reload = 1;
            }
        } else if (drum_page == 2u) {                  /* SOUND (2.7) */
            if (k == 0) {
                uint8_t l = (uint8_t)clamp(drum_lane + s, 0, DRUM_LANES - 1);
                if (l != drum_lane) audition_lane(l);
                drum_lane = l;
            }
            if (k == 1 || k == 2) {                    /* TUNE, DECAY: the next hit has them (heard at once) */
                int8_t *p = k == 1 ? &drum_tune[drum_lane] : &drum_dec[drum_lane];
                int32_t lo = k == 1 ? DRUM_TUNE_MIN : DRUM_DEC_MIN, hi = k == 1 ? DRUM_TUNE_MAX : DRUM_DEC_MAX;
                int8_t nv = (int8_t)clamp(*p + s, lo, hi);
                if (nv != *p) {
                    *p = nv;
                    if (!song.playing)
                        audition_lane(drum_lane);
                }
            }
            if (k == 3) drum_body[kit][drum_lane] = (int8_t)clamp((int32_t)drum_body[kit][drum_lane] + s, -4, 4);
        } else {
            if (k == 0) TDRUM->p[P_E0] = (int16_t)clamp(TDRUM->p[P_E0] + s, 0, DRUM_KITS - 1);
            if (k == 1) TDRUM->p[P_E1] = (int16_t)!TDRUM->p[P_E1];
            if (k == 2) song.g[G_DRREV] = (int16_t)clamp(song.g[G_DRREV] + s, 0, 127);
            if (k == 3) TDRUM->p[P_PAN] = (int16_t)clamp(TDRUM->p[P_PAN] + s, -64, 63);
        }
    }
}

/* ---------------------------------------------------------------- REC --- */
/* a big seven-segment digit, TE style: w x h, segments t thick */
UI_SMALL static void te_digit(int32_t x, int32_t y, int32_t w, int32_t h, int32_t t, uint32_t d, uint16_t c)
{
    static const uint8_t SEG[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};   /* gfedcba */
    uint32_t m = SEG[d % 10u];
    int32_t hh = h / 2;
    if (m & 0x01) cv_rect(x + t, y, w - 2 * t, t, c);                       /* a */
    if (m & 0x02) cv_rect(x + w - t, y + t, t, hh - t, c);                  /* b */
    if (m & 0x04) cv_rect(x + w - t, y + hh, t, hh - t, c);                 /* c */
    if (m & 0x08) cv_rect(x + t, y + h - t, w - 2 * t, t, c);               /* d */
    if (m & 0x10) cv_rect(x, y + hh, t, hh - t, c);                         /* e */
    if (m & 0x20) cv_rect(x, y + t, t, hh - t, c);                          /* f */
    if (m & 0x40) cv_rect(x + t, y + hh - t / 2, w - 2 * t, t, c);          /* g */
}

static uint8_t rec_shown;
/* Five real project tracks (four synths + DRUM), compact enough to stay fully
 * visible on the REC page.  The recorder itself already uses NTRK everywhere;
 * this panel must never crop its fifth status lane. */
UI_SMALL static void rec_rows(uint32_t rt, uint32_t take, uint32_t y0, uint32_t *cache)
{
    /* Armed REC has room for 17-pixel lanes; count-in/free-take retain the
     * compact lanes so they do not cover their timer / footer. */
    uint32_t row_h = y0 < 120u ? 17u : 15u;
    uint32_t lane_h = row_h - 1u, step_h = row_h == 17u ? 7u : 6u;
    uint32_t sig = rt * 3u + rec_wait + take * 5u + drum_kit() * 977u + y0 + row_h, i, j;
    for (i = 0; i < NTRK; i++) {
        char b[16];
        if (i == TRK_DRUM) str_cpy(b, DRUM_KIT_NAMES[drum_kit()], sizeof b);
        else trk_short_name(i, b);
        sig = studio_hash(sig, b) + (uint32_t)trk[i].p[P_SLEN] * 31u;
        for (j = 0; j < NSTEP; j++) sig = sig * 3u + (uint32_t)trk_step_on(&trk[i], j);
    }
    if (!ui.force && sig == *cache)
        return;
    *cache = sig;
    /* Synthwave multitrack recorder: the data, arming and step previews are
     * unchanged; this is only a new visual treatment for the REC screen. */
    cv_begin(240, row_h * NTRK + 1u, RGB(5, 2, 24));
    for (i = 0; i < NTRK; i++) {
        const track_t *t = &trk[i];
        uint32_t len = (uint32_t)clamp(t->p[P_SLEN], 1, 64), armed = i == rt;
        int32_t y = (int32_t)(i * row_h);
        char b[16];
        uint32_t ci = i < 4u ? i : 3u;
        uint16_t base = i == TRK_DRUM ? RGB(255, 178, 0) : TE_COL[ci];
        uint16_t lane = armed ? RGB(255, 73, 215) : base;
        cv_rect(4, y + 1, 232, lane_h, RGB(9, 4, 38));
        cv_rect(4, y + 1, 232, 2, lane);
        cv_rect(4, y + (int32_t)row_h - 2, 232, 2, armed ? RGB(128, 20, 145) : TE_DIM[ci]);
        cv_rect(4, y + 1, 2, lane_h, armed ? RGB(255, 73, 215) : TE_DIM[ci]);
        cv_rect(7, y + 5, 8, 7, lane);
        if (i == TRK_DRUM) str_cpy(b, DRUM_KIT_NAMES[drum_kit()], sizeof b);
        else trk_short_name(i, b);
        b[10] = 0;
        cv_text(20, y + 1, &FONT_TINY, b, C_WHITE);
        for (j = 0; j < 16u; j++) {
            uint32_t a = j * len / 16u, z = (j + 1u) * len / 16u, k, on = 0;
            if (z == a) z = a + 1u;
            for (k = a; k < z && k < NSTEP; k++) if (trk_step_on(t, k)) on = 1;
            cv_rect(105 + (int32_t)j * 8, y + 6, 6, step_h, on ? lane : RGB(24, 13, 65));
        /* The fuchsia lane border is the arm/live indication.  Do not add a
         * word here: short preset names and the step grid need all the row. */
        }
    }
    cv_blit(0, y0);
}

/* REC armed (stopped: waiting for the first note, or PLAY), its count-in, or a free take running
 * (seq.c). Armed, the dials say how it records: KNOB 1 MODE free / tempo (an empty project),
 * KNOB 2 LENGTH (1, 2 or 4 bars), KNOB 3 START note / count, KNOB 4 QUANT on / off (2.7) (ui_input.c rec_knobs). The four tracks
 * stay in view; the REC LED blinks while armed, is lit during the take. */
UI_SMALL static void rec_screen_draw(void)
{
    static uint32_t head, body, rows, foot, dials;
    static uint8_t layout;
    uint32_t sig, take = ft_on, empty = take || project_empty(), rt = take ? ft_trk % NTRK : song.sel;
    uint32_t blink = (fm1_ms / 250u) & 1u, secs = take ? ft_t * CTL / FS : 0u, bars = 0, bpm = 0;
    uint32_t lay = take ? 1u : 2u, free = empty && !rec_tempo && !take, count = ci_on;
    uint32_t rec_body_h = count ? 64u : 56u, rec_rows_y = count ? 106u : 98u;
    if (take)
        bars = ft_fit(ft_t, &bpm);
    if (!rec_shown || lay != layout) {
        lcd_fill(0, 0, 240, 240, C_BLACK);
        ui.force = 1;
    }
    rec_shown = 1;
    layout = (uint8_t)lay;
    te_header(take ? "free take" : count ? "count-in" : "rec ready", RGB(255, 73, 215), &head);
    if (take) {                                         /* free take: the time, the loop it makes */
        sig = 1000003u + rt * 7919u + blink * 31u + secs * 131u + bars * 17u + bpm * 3u;
        if (ui.force || sig != body) {
            char b[24];
            uint32_t n = secs > 99u ? 99u : secs;
            body = sig;
            cv_begin(240, 106, C_BLACK);
            te_disc(18, 30, 9, RGB(255, 73, 215));
            if (n >= 10u)
                te_digit(36, 4, 32, 56, 7, n / 10u, C_WHITE);
            te_digit(76, 4, 32, 56, 7, n % 10u, C_WHITE);
            cv_text(112, 44, &FONT_TINY, "s", TE_G3);
            cv_rect(132, 6, 1, 54, TE_G1);
            if (bars) {
                fmt_int(b, (int32_t)bars);
                cv_text(146, 4, &FONT_L, b, TE_COL[rt & 3u]);
                cv_text(146 + text_w(&FONT_L, b) + 6, 18, &FONT_TINY, bars == 1u ? "bar" : "bars", TE_G3);
                fmt_int(b, (int32_t)bpm);
                cv_text(146, 38, &FONT_S, b, RGB(0, 245, 255));
                cv_text(146 + text_w(&FONT_S, b) + 4, 46, &FONT_TINY, "bpm", RGB(255, 73, 215));
            } else {
                cv_text(146, 4, &FONT_L, "-", TE_G3);
            }
            te_text_c(120, 80, "press rec on the 1", TE_RED);
            cv_blit(0, 42);
        }
        rec_rows(rt, take, 148u, &rows);
        if (ui.force || foot != 1u) {
            foot = 1u;
            cv_begin(240, 16, C_BLACK);
            cv_text(4, 0, &FONT_TINY, "rec: close", TE_G3);
            cv_text(236 - text_w(&FONT_TINY, "play: drop"), 0, &FONT_TINY, "play: drop", TE_G3);
            cv_blit(0, 224);
        }
        return;
    }
    foot = 0;
    /* armed / counting in: what happens next */
    sig = 2000003u + empty * 7u + free * 11u + rec_count * 13u + count * 17u + ci_beat * 19u + blink * 31u +
          rec_quant_off * 37u;
    if (ui.force || sig != body) {
        static const char *const L1[3] = {"play freely", "play a note", "press play"};
        static const char *const L2[3] = {"then rec on the 1", "it starts the loop", "4 clicks, then rec"};
        uint32_t m = free ? 0u : rec_count ? 2u : 1u;
        body = sig;
        cv_begin(240, rec_body_h, RGB(9, 2, 29));
        cv_rect(5, 1, 230, rec_body_h - 2u, RGB(20, 4, 48));
        cv_rect(5, 1, 230, 2, RGB(255, 73, 215));
        cv_rect(5, (int32_t)rec_body_h - 3, 230, 2, RGB(0, 160, 200));
        cv_rect(5, 1, 2, rec_body_h - 2u, RGB(120, 18, 145));
        cv_rect(233, 1, 2, rec_body_h - 2u, RGB(0, 110, 150));
        if (count) {                                    /* the count-in: 4, 3, 2, 1 */
            te_digit(96, 4, 30, 54, 6, 4u - (ci_beat > 3u ? 3u : ci_beat), C_WHITE);
            te_disc(60, 31, 12, RGB(255, 73, 215));
            cv_text(144, 14, &FONT_TINY, "COUNT-IN", RGB(0, 225, 255));
            cv_text(144, 34, &FONT_TINY, "REC: CANCEL", C_WHITE);
        } else {
            /* Small synthwave sun: purely decorative, replacing the old REC dot. */
            te_disc(28, 29, 15, RGB(255, 73, 215));
            cv_rect(14, 34, 29, 2, RGB(20, 4, 48));
            cv_rect(16, 38, 25, 2, RGB(20, 4, 48));
            cv_rect(19, 42, 19, 2, RGB(20, 4, 48));
            cv_text(60, 5, &FONT_TINY, "RECORDER READY", RGB(255, 73, 215));
            cv_text(60, 20, &FONT_TINY, L1[m], C_WHITE);
            cv_text(60, 35, &FONT_TINY, L2[m], RGB(0, 225, 255));
            cv_rect(60, 58, 160, 1, RGB(70, 24, 105));
            { uint32_t q; for (q = 0; q < 9u; q++)
                cv_rect(60 + (int32_t)q * 20, 56, 1, 5, RGB(0, 170, 205)); }
        }
        cv_blit(0, 42);
    }
    rec_rows(rt, 0u, rec_rows_y, &rows);
    {   /* the dials: how it records */
        static char v[3][10];
        static const char *const LAB_E[4] = {"mode", "length", "start", "quant"};
        static const char *const LAB_F[4] = {"mode", "", "", "quant"};
        static const char *const LAB_N[4] = {"", "length", "start", "quant"};
        static const char *const LAB_0[4] = {"", "", "", ""};
        const char *val[4] = {v[0], v[1], v[2], rec_quant_off ? "off" : "on"};   /* (2.7) QUANT */
        int32_t ratio[4] = {0, 0, 0, 0};
        uint32_t len = (uint32_t)clamp(TSEL->p[P_SLEN], 1, 64);
        str_cpy(v[0], rec_tempo ? "tempo" : "free", sizeof v[0]);
        if (len % 16u == 0u) {
            fmt_int(v[1], (int32_t)(len / 16u));
            str_cpy(v[1] + str_len(v[1]), len == 16u ? " bar" : " bars", 6);
        } else {
            fmt_int(v[1], (int32_t)len);
            str_cpy(v[1] + str_len(v[1]), " st", 4);
        }
        str_cpy(v[2], rec_count ? "count" : "note", sizeof v[2]);
        ratio[0] = rec_tempo ? 1000 : 0;
        ratio[1] = (int32_t)(len - 1u) * 1000 / 63;
        ratio[2] = rec_count ? 1000 : 0;
        ratio[3] = rec_quant_off ? 0 : 1000;
        {
            const char *const *lab = count ? LAB_0 : !empty ? LAB_N : free ? LAB_F : LAB_E;
            uint32_t k;
            for (k = 0; k < 4u; k++)
                if (!lab[k][0])
                    val[k] = "";                        /* (a dial not shown: no value either) */
            te_dials(184, lab, val, ratio, rt * 7u + count * 3u, &dials);
            if (!count && !ui.msg_t) {                  /* the REC choices, including FREE and ON, are neon fuchsia */
                cv_begin(240, 16, C_BLACK);
                for (k = 0; k < 4u; k++)
                    te_text_c(30 + 60 * (int32_t)k, 0, val[k], RGB(255, 73, 215));
                cv_blit(0, 224);
            }
        }
    }
}

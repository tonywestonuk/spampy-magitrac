/* SPDX-License-Identifier: GPL-3.0-only */
/* (Magitrac build) THE USB-C LINK to the Magitrac server: its MIDI at 4 Mbaud over a plain USB-C cable, no USB.
 *
 * The server asks on the jack: F0 7D 4D 47 04 F7 (sent with its MIDI setup). Unless a computer has our USB, USB is
 * detached and UART2 takes the data lines: RX on D+ (pad mode M0), TX on D- (output channel 0), 4 Mbaud (as the link
 * test proved them on UART1; the jack keeps UART1). We send ALIVE every 100 ms; once the server has heard one it
 * sends its MIDI this way too (a copy of what goes out on its DIN, still read by the Nord), and from its first frame
 * the link is UP: the jack is muted, the same MIDI comes here first (and ~1 ms sooner a message).
 * No frame from it for 0.4 s: every note off, the jack back, USB back (usb_retry re-enumerates within a second).
 * Nothing from it within 3 s of the ask: the same, without the notes off.
 *
 * Frames, both ways (shaped as the link test's): F0 type payload c0 c1 c2 F7. Every byte between F0 and F7 is 7-bit,
 * so never UM_EMPTY (the ring is read by content); c = CRC-16/CCITT (0x1021, init 0xFFFF) of type + payload, in 7-bit
 * groups, low first. A broken frame is dropped. Types:
 *   1 MIDI (server -> us): whole messages, each its status with bit 7 clear, then its data bytes; a SysEx is 70, its
 *     length, then the bytes between its F0 and F7. Running status never crosses a frame.
 *   2 ALIVE from us: the version (1), our state, then the channels only our synth tracks play (lk_mask, 16 bits in
 *     7-bit groups, low first): while we are UP the server sends those on the link only, not on DIN. Then flags: bit 0
 *     KEYS (REC lit, ui_input.c): the server sends its keyboard as type 15 and plays nothing with it itself.
 *   3 ALIVE from the server: the version, its state.
 *   4 PATCH from us: a sound picked on our panel (ui.c pc_watch): the track's channel (0-15), then its Program Change
 *     number n as n / 128, n % 128 (the bank a CC32 selects, the program); the server puts it into the song's column.
 *   5 TEMPO from us: the tempo set on our panel (ui.c pc_watch), BPM in 2 7-bit groups; the song's BPM on the server.
 *   The server's ALIVE carries its live tempo after its state (BPM, 2 7-bit groups): ours follows it (pc_watch).
 *   6 SFREQ from us, the soundfonts (sfont.c): an op, then 1 PREP n, id (5 groups) / 2 GET offset (3 groups),
 *     length (2 groups) / 4 FILES f (2 groups) / 5 NAMES n (2 groups), how many (up to 4).
 *   10 SFFILES (server): status (0 ok, 1 still listing: ask again, 2 none), f, the files, the sounds (2 groups each),
 *     then from file f, as many as fit: its first sound, its sounds (2 groups each), its name (up to 16), 0.
 *   11 SFNAMES (server): n, the sounds (2 groups each), how many, then each: its id (5 groups), its name (up to 20),
 *     0 (n's file's only).  8 SFSTAT: status (0 ready, 1 converting, 2 failed, 3 no such preset now), n,
 *     the image's length (3 groups).  9 SFDATA: offset (3 groups), then the image's bytes from there, packed 7 to 8
 *     (a byte of top bits, then the 7 bytes' low 7 bits), up to 96 bytes a frame.
 *   12 SQREQ from us, 13 SQINFO and 14 SQDATA (server): the SQ-80's names, programs and wave ROM (sq80_link.c).
 *   15 KEYS (server): one channel message from its MIDI in, as a type 1 message, for the selected track whatever its
 *     channel (seq.c keys_msg). A note's off follows its on, there and here, after KEYS goes off too.
 * Each end takes only the other's types: until the server drives D+ it is only pulled up, and our own frames on D-
 * (the same twisted pair) can come back on it whole; taken as the server's, they would mute the jack for nothing.
 * The other end: magitrac_server_s3/fm1_link.cpp. */
#if MG_LINK
#define LK_RING 1024u
#define LK_BAUD 4000000u
#define LK_PIN_DP 60u                                 /* USB D+ of pair A, as an input-channel source */
#define LK_ALIVE_MS 100u
#define LK_LOST_MS 400u                               /* (frames that landed while a flash write stalled us count:
                                                       * the ring is drained first) */
#define LK_ARM_MS 3000u
#define LK_VERSION 1u
enum { LK_OFF, LK_ARMED, LK_UP };
static volatile uint8_t lk_ring[LK_RING] __attribute__((aligned(16)));
static volatile uint8_t lk_tx[16] __attribute__((aligned(16)));
static volatile uint8_t lk_state;
static uint32_t lk_rd, lk_t0, lk_rx_ms, lk_tx_ms;
static uint8_t lk_buf[128], lk_n, lk_in, lk_tx_busy;   /* (the largest frame: SFDATA, 117 bytes) */
static uint32_t lk_good, lk_bad, lk_echo;             /* the server's frames: checked, broken; our own ALIVEs back */
static volatile uint16_t lk_patch_want[4];            /* per synth track: a picked sound's number + 1 (ui.c pc_watch) */
static volatile uint16_t lk_patch_sent[4];            /* the last one lk_poll sent */
static volatile uint16_t lk_bpm_want, lk_bpm_sent;     /* a tempo set on the panel (pc_watch); the last one sent */
static volatile uint16_t lk_srv_bpm;                   /* the server's live tempo (its ALIVE), 0 = not heard yet */
static volatile uint8_t lk_keys;                       /* KEYS (REC): the server's keyboard plays the selected track */
static volatile uint8_t lk_alive_now;                  /* KEYS changed: an ALIVE at once */
#ifndef MG_SFONT
#define MG_SFONT 1                                    /* the server's SoundFonts on the PRESETS knob (sfont.c) */
#endif
#if MG_SFONT
static volatile uint8_t lk_sf_req[11], lk_sf_n;       /* a soundfont request (sfont.c, main loop) for lk_poll to send */
static void sf_rx(uint32_t type, const uint8_t *p, uint32_t n);   /* (ISR) the server's soundfont frames (sfont.c) */
static uint32_t sf_total(void);                       /* the soundfont files at the PRESETS list's end (0: none now) */
static int sf_pos(const track_t *t, uint32_t *f);     /* the track's file among them (browsing, or loaded) */
static void sf_pick(uint32_t f);                      /* the PRESETS knob landed on file f (the selected track) */
static void sf_cancel(void);                          /* the knob moved off them */
static const char *sf_name(uint32_t f);               /* file f's name (0: asked for) */
static int sf_slot_of(const track_t *t, uint32_t *k); /* the track plays a soundfont slot */
static int sf_track_name(const track_t *t, char *b, uint32_t size);
static int sf_sel_state(void);                        /* SEL's light: 0 not a soundfont track, 1 flashing, 2 lit */
static int sf_sel_tap(void);                          /* SEL tapped on a soundfont track: sounds, then load (1) */
static int sf_home_tap(void);                         /* HOME while SEL is lit: back to the files (1) */
static int sf_sel_on(void);                           /* the PRESETS knob steps the sounds in the file */
static void sf_step_sound(int32_t s);                 /* ...by s */
static int sf_tree(uint32_t *base, uint32_t *count, uint32_t *cur, char *fname, uint32_t size);   /* the browser */
static void sf_sound_name(uint32_t n, char *b, uint32_t size);
static void pb_open(void);                            /* the preset browser (ui_studio.c) */
static void sf_poll(void);
#define SF_ENG (NENGINES + 1u)                        /* (base_at) a soundfont entry */
#endif
static volatile uint8_t lk_sq_req[8], lk_sq_n;        /* an SQ-80 request (sq80_link.c, main loop) for lk_poll to send */
static void sq_rx(uint32_t type, const uint8_t *p, uint32_t n);   /* (ISR) the server's SQ-80 frames (sq80_link.c) */

static uint32_t lk_crc(const uint8_t *p, uint32_t n)
{
    uint32_t c = 0xFFFFu, i, k;
    for (i = 0; i < n; i++) {
        c ^= (uint32_t)p[i] << 8;
        for (k = 0; k < 8u; k++)
            c = (c & 0x8000u) ? (c << 1) ^ 0x1021u : c << 1;
        c &= 0xFFFFu;
    }
    return c;
}

/* the channels only our synth tracks play (IN = NOTES): the server stops sending them on DIN while we're UP. Not the
 * drum channel: 10 is the GM drum channel the SAM2695 plays on too */
static uint32_t lk_mask(void)
{
    uint32_t m = 0, i;
    int32_t v;
    if (song.g[G_ROUTE] != 0)
        return 0;
    for (i = 0; i < 4u; i++) {
        v = song.g[TRK_CH[i]];
        if (v >= 1 && v <= 16 && v != song.g[G_DRCH])
            m |= 1u << (v - 1);
    }
    return m;
}

static void lk_send(const uint8_t *f, uint32_t n)      /* (TIMER5 ISR, TX free) one frame: type + payload, n <= 11 */
{
    uint32_t c = lk_crc(f, n), i;
    lk_tx[0] = 0xF0u;
    for (i = 0; i < n; i++)
        lk_tx[1u + i] = f[i];
    lk_tx[1u + n] = (uint8_t)(c & 0x7Fu);
    lk_tx[2u + n] = (uint8_t)((c >> 7) & 0x7Fu);
    lk_tx[3u + n] = (uint8_t)(c >> 14);
    lk_tx[4u + n] = 0xF7u;
    fm1_uart2_tx_dma(lk_tx, n + 5u);
    lk_tx_busy = 1;
}

static void lk_release(void)                          /* (TIMER5 ISR) the lines back to USB, the jack back */
{
    fm1_uart2_off();
    fm1_usb_dm_och0(0, 0);
    fm1_usb_off();                                    /* the pads as a detach leaves them: usb_start sets them up */
    um_mute = 0;
    lk_srv_bpm = 0;
    lk_state = LK_OFF;
    usb.detached = 0;                                 /* (main loop: usb_retry) */
}

static void lk_frame(uint32_t now)
{
    uint32_t n = lk_n, c, i, s, k;
    if (n < 4u) {
        lk_bad++;
        return;
    }
    n -= 3u;                                          /* type + payload */
    c = lk_crc(lk_buf, n);
    if (lk_buf[n] != (c & 0x7Fu) || lk_buf[n + 1u] != ((c >> 7) & 0x7Fu) || lk_buf[n + 2u] != (c >> 14)) {
        lk_bad++;
        return;
    }
    if (lk_buf[0] == 2u || lk_buf[0] == 4u || lk_buf[0] == 5u || lk_buf[0] == 6u || lk_buf[0] == 12u) {
        lk_echo++;                                    /* ours (ALIVE, PATCH, TEMPO, SFREQ, SQREQ) coming back: not the server */
        return;
    }
    lk_good++;
    lk_rx_ms = now;
    if (lk_state == LK_ARMED) {
        lk_state = LK_UP;
        um_mute = 1;
    }
    if (lk_buf[0] == 3u && n >= 5u)
        lk_srv_bpm = (uint16_t)(lk_buf[3] | lk_buf[4] << 7);
#if MG_SFONT
    if (lk_buf[0] >= 8u && lk_buf[0] <= 11u)
        sf_rx(lk_buf[0], lk_buf + 1, n - 1u);
#endif
    if (lk_buf[0] == 13u || lk_buf[0] == 14u) {
        sq_rx(lk_buf[0], lk_buf + 1, n - 1u);
        return;
    }
    if (lk_buf[0] == 15u && n >= 3u) {                /* KEYS: for the selected track */
        s = lk_buf[1] | 0x80u;
        if (s < 0xF0u)
            um_keys(s, lk_buf[2], um_len(s) == 2u && n >= 4u ? lk_buf[3] : 0u);
        return;
    }
    if (lk_buf[0] != 1u)
        return;                                       /* the server's ALIVE (and types to come): heard */
    for (i = 1; i < n;) {
        s = lk_buf[i++] | 0x80u;
        if (s == 0xF0u) {
            if (i >= n)
                return;
            k = lk_buf[i++];
            if (i + k > n)
                return;
            um_sysex_take(lk_buf + i, k);
            i += k;
        } else if (s >= 0xF8u) {
            um_realtime(s);
        } else if (s < 0xF0u) {
            k = um_len(s);
            if (i + k > n)
                return;
            um_channel(s, lk_buf[i], k == 2u ? lk_buf[i + 1u] : 0u);
            i += k;
        } else {                                      /* system common: passed over with its data */
            i += s == 0xF2u ? 2u : (s == 0xF1u || s == 0xF3u) ? 1u : 0u;
        }
    }
}

static void lk_poll(void)                             /* TIMER5 ISR, every tick (10 kHz) while the link is on */
{
    uint32_t now = fm1_ms, n;
    if (lk_state == LK_OFF)
        return;
    fm1_uart2_rx_take();
    for (n = 0; n < LK_RING; n++) {                   /* as um_drain: by content */
        uint32_t b = lk_ring[lk_rd];
        if (b == UM_EMPTY) {
            if (lk_ring[(lk_rd + 1u) & (LK_RING - 1u)] == UM_EMPTY)
                break;
            b = lk_ring[lk_rd];                       /* the DMA writes in order: this one has landed too */
        }
        lk_ring[lk_rd] = UM_EMPTY;
        lk_rd = (lk_rd + 1u) & (LK_RING - 1u);
        if (b == 0xF0u) {
            lk_in = 1;
            lk_n = 0;
        } else if (!lk_in) {
        } else if (b == 0xF7u) {
            lk_in = 0;
            lk_frame(now);
        } else if (b >= 0x80u || lk_n >= sizeof lk_buf) {
            lk_in = 0;
            lk_bad++;
        } else {
            lk_buf[lk_n++] = (uint8_t)b;
        }
    }
    if (lk_state == LK_UP ? now - lk_rx_ms > LK_LOST_MS : now - lk_t0 > LK_ARM_MS) {
        if (lk_state == LK_UP)
            panic_req = (uint8_t)((1u << NTRK) - 1u);  /* (whatever the server left sounding) */
        lk_release();
        return;
    }
    if (lk_tx_busy && !fm1_uart2_tx_done())
        return;                                       /* the last ALIVE still going out */
    lk_tx_busy = 0;
    if (lk_state == LK_UP && lk_bpm_want != lk_bpm_sent) {   /* a tempo set on the panel first */
        uint8_t f[3];
        uint32_t w = lk_bpm_want;
        lk_bpm_sent = (uint16_t)w;
        f[0] = 5u;
        f[1] = (uint8_t)(w & 0x7Fu);
        f[2] = (uint8_t)((w >> 7) & 0x7Fu);
        lk_send(f, 3u);
        return;
    }
    if (lk_state == LK_UP && song.g[G_ROUTE] == 0) {  /* then a picked sound (IN = NOTES: the tracks' channels) */
        uint32_t i, w;
        int32_t ch;
        for (i = 0; i < 4u; i++) {
            w = lk_patch_want[i];
            if (w == lk_patch_sent[i])
                continue;
            lk_patch_sent[i] = (uint16_t)w;
            ch = song.g[TRK_CH[i]];
            if (w && ch >= 1 && ch <= 16) {
                uint8_t f[4];
                f[0] = 4u;
                f[1] = (uint8_t)(ch - 1);
                f[2] = (uint8_t)(((w - 1u) >> 7) & 0x7Fu);
                f[3] = (uint8_t)((w - 1u) & 0x7Fu);
                lk_send(f, 4u);
                return;
            }
        }
    }
#if MG_SFONT
    if (lk_state == LK_UP && lk_sf_n) {               /* then a soundfont request */
        uint8_t f[11];
        uint32_t i, k = lk_sf_n;
        for (i = 0; i < k && i < sizeof f; i++)
            f[i] = lk_sf_req[i];
        lk_sf_n = 0;
        lk_send(f, i);
        return;
    }
#endif
    if (lk_state == LK_UP && lk_sq_n) {               /* then an SQ-80 request */
        uint8_t f[8];
        uint32_t i, k = lk_sq_n;
        for (i = 0; i < k && i < sizeof f; i++)
            f[i] = lk_sq_req[i];
        lk_sq_n = 0;
        lk_send(f, i);
        return;
    }
    if (lk_alive_now || now - lk_tx_ms >= LK_ALIVE_MS) {
        uint8_t f[7];
        uint32_t m = lk_mask();
        lk_alive_now = 0;
        f[0] = 2u;
        f[1] = LK_VERSION;
        f[2] = lk_state;
        f[3] = (uint8_t)(m & 0x7Fu);
        f[4] = (uint8_t)((m >> 7) & 0x7Fu);
        f[5] = (uint8_t)(m >> 14);
        f[6] = (uint8_t)(lk_keys ? 1u : 0u);
        lk_send(f, 7u);
        lk_tx_ms = now;
    }
}

static uint32_t lk_begin(void)                        /* main loop (mg_poll): the server asked; 0 = a computer has us */
{
    uint32_t i;
    if (lk_state != LK_OFF)
        return 1;
    if (usb.config && !usb.suspended)
        return 0;                                     /* (an install, the editor): never cut it off */
    fm1_irq_off();
    usb_detach();                                     /* (no retry until lk_release) */
    usb.config = 0;
    for (i = 0; i < LK_RING; i++)
        lk_ring[i] = UM_EMPTY;
    lk_rd = 0;
    lk_in = 0;
    lk_tx_busy = 0;
    fm1_usb_pads_input(1u << 11);                     /* both pads digital inputs, D+ in pad mode M0 */
    fm1_uart2_link_init(lk_ring, LK_RING, LK_PIN_DP, LK_BAUD);
    fm1_uart2_tx_och0();
    fm1_usb_dm_och0(1, 0);                            /* D-: output channel 0 (the link test's set-up A) */
    lk_t0 = fm1_ms;
    lk_tx_ms = fm1_ms - LK_ALIVE_MS;                  /* the first ALIVE at once */
    lk_state = LK_ARMED;
    fm1_irq_on();
    return 1;
}
#define LK_SHOWN (lk_state == LK_UP)
#define LK_KEYS_LIT (lk_keys && lk_state == LK_UP)    /* REC's light: KEYS on and the link up */
#else
#define LK_SHOWN 0
#define LK_KEYS_LIT 0
#endif /* MG_LINK */

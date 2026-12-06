/* SPDX-License-Identifier: GPL-3.0-only */
/* (Magitrac build) USB-C LINK TEST. The Magitrac server sends F0 7D 4D 47 03 <seconds> F7 on the jack, then drives its
 * USB-C data lines (cable straight into ours) as a plain UART: frames F0 s0 s1 s2 baud p0..p55 F7, every byte below
 * 0x80 between F0 and F7 (so never UM_EMPTY), the payload a known sequence from the frame number. Here USB is detached,
 * UART1 (the jack's: no MIDI meanwhile) reads from a USB pin through input channel 1, and the TIMER5 ISR counts good,
 * bad and lost frames. With no good frame for 150 ms it moves on through 1 / 2 / 4 Mbaud x D+ / D- x 4 pad modes
 * (D+ in pad mode 0 is the one that works); once a pin + mode has worked, through its bauds. While locked on D+ it
 * also sends frames back on D- (UART1 TX through output channel 0, the pad set up as the SDK maps a UART TX), every
 * 3 ms at the same baud, alternating two pad set-ups every 2 s (code byte: baud | set-up << 4; payload seed
 * 0x1B873593); the server counts them on its screen. At the end the counts stay on screen; OCT- restarts the FM-1
 * (USB and MIDI back as at power-on). Nothing changes until the SysEx comes. */
#if MG_LINKTEST
#define LT_RING 4096u
#define LT_NC 24u                                 /* combos: baud (3) x pin (2) x pad mode (4) */
#define LT_PAY 56u
static volatile uint8_t lt_ring[LT_RING] __attribute__((aligned(16)));
static const uint32_t LT_BAUD[3] = {1000000u, 2000000u, 4000000u};
static volatile uint8_t lt_on;
static volatile uint32_t lt_combo, lt_end_ms, lt_good_ms, lt_combo_ms, lt_rd;
static volatile uint8_t lt_srv_baud;              /* the baud code the server's frames carry (0 none, 1..3) */
static struct { uint32_t good, bad, lost, bytes; } lt_st[LT_NC];
static uint8_t lt_buf[64], lt_in, lt_have, lt_miss;
static int8_t lt_grp = -1;                        /* the pin + pad mode that last gave a good frame */
static uint32_t lt_n, lt_last;
static volatile uint8_t lt_txbuf[64] __attribute__((aligned(16)));
static volatile uint8_t lt_done;                  /* the time is up: counts frozen, nothing sent */
static uint8_t lt_tx_cfg, lt_tx_busy;             /* D- sending: 0 off, 1 output channel, 2 the same + USB_IO bit 8 */
static uint32_t lt_tx_seq, lt_tx_ms, lt_tx_frames[2];
#define LT_DWELL_MS 150u                          /* no good frame this long: try the next combo */

static uint32_t lt_baud(uint32_t c) { return LT_BAUD[c % 3u]; }
static uint32_t lt_pin(uint32_t c) { return 60u + (c / 3u) % 2u; }   /* 60 D+, 61 D- (pair A) */
static uint32_t lt_mode(uint32_t c) { return c / 6u; }               /* index into LT_IO */
static const uint16_t LT_IO[4] = {1u << 11, (1u << 11) | (1u << 12), 0, 1u << 12};   /* the likely IO mode first */

static void lt_config(uint32_t c)                 /* (ISR, or IRQs off) */
{
    uint32_t i;
    fm1_usb_pads_input(LT_IO[lt_mode(c)]);        /* the USB controller off, both pads digital inputs */
    for (i = 0; i < LT_RING; i++)
        lt_ring[i] = UM_EMPTY;
    lt_rd = 0;
    lt_in = 0;
    lt_have = 0;                                  /* "lost" counts gaps within one lock only */
    lt_tx_cfg = 0;                                /* the pads were rewritten: D- is an input again */
    lt_tx_busy = 0;
    fm1_uart1_link_init(lt_ring, LT_RING, lt_pin(c), lt_baud(c));
    lt_combo = c;
    lt_combo_ms = fm1_ms;
}

/* a broken frame counts only while this combo is receiving the stream (a good one in the last 3 ms): the noise
 * read at a wrong baud or pin while hunting is not an error */
static void lt_bad(uint32_t c, uint32_t now)
{
    if (now - lt_good_ms <= 3u)
        lt_st[c].bad++;
}

static void lt_frame(uint32_t c, uint32_t now)
{
    uint32_t seq, x, i;
    if (lt_n != 4u + LT_PAY) {
        lt_bad(c, now);
        return;
    }
    seq = lt_buf[0] | (uint32_t)lt_buf[1] << 7 | (uint32_t)lt_buf[2] << 14;
    x = seq * 2654435761u ^ 0x5BD1E995u;          /* the server's generator (magitrac_server_s3 link_test.cpp) */
    for (i = 0; i < LT_PAY; i++) {
        x = x * 1103515245u + 12345u;
        if (lt_buf[4u + i] != ((x >> 16) & 0x7Fu)) {
            lt_bad(c, now);
            return;
        }
    }
    lt_st[c].good++;
    if (lt_have && seq > lt_last && seq - lt_last < 100000u)
        lt_st[c].lost += seq - lt_last - 1u;
    lt_last = seq;
    lt_have = 1;
    lt_srv_baud = lt_buf[3];
    lt_good_ms = now;
    lt_grp = (int8_t)(c / 3u);
    lt_miss = 0;
}

static void lt_byte(uint32_t b, uint32_t c, uint32_t now)
{
    if (b == 0xF0u) {
        lt_in = 1;
        lt_n = 0;
    } else if (!lt_in) {
    } else if (b == 0xF7u) {
        lt_in = 0;
        lt_frame(c, now);
    } else if (b >= 0x80u || lt_n >= sizeof lt_buf) {
        lt_in = 0;
        lt_bad(c, now);
    } else {
        lt_buf[lt_n++] = (uint8_t)b;
    }
}

/* the frames back to the server on D-, while the server's stream is locked on D+ (TIMER5 ISR) */
static void lt_tx(uint32_t now)
{
    uint32_t want = 0, c = lt_combo, seq, x, i, n = 0;
    if (!lt_done && now - lt_good_ms <= LT_DWELL_MS && lt_pin(c) == 60u)
        want = 1u + ((now / 2000u) & 1u);
    if (lt_tx_busy && !fm1_uart1_tx_done())
        return;                                   /* a frame still going out */
    lt_tx_busy = 0;
    if (want != lt_tx_cfg) {
        if (want) {
            fm1_uart1_tx_och0();
            fm1_usb_dm_och0(1, want == 2u);
        } else {
            fm1_usb_dm_och0(0, 0);
        }
        lt_tx_cfg = (uint8_t)want;
    }
    if (!want || now - lt_tx_ms < 3u)
        return;
    seq = lt_tx_seq++ & 0x1FFFFFu;
    lt_txbuf[n++] = 0xF0;
    lt_txbuf[n++] = (uint8_t)(seq & 0x7Fu);
    lt_txbuf[n++] = (uint8_t)((seq >> 7) & 0x7Fu);
    lt_txbuf[n++] = (uint8_t)((seq >> 14) & 0x7Fu);
    lt_txbuf[n++] = (uint8_t)((c % 3u + 1u) | (want << 4));
    x = seq * 2654435761u ^ 0x1B873593u;          /* (link_test.cpp checks it) */
    for (i = 0; i < LT_PAY; i++) {
        x = x * 1103515245u + 12345u;
        lt_txbuf[n++] = (uint8_t)((x >> 16) & 0x7Fu);
    }
    lt_txbuf[n++] = 0xF7;
    fm1_uart1_tx_dma(lt_txbuf, n);
    lt_tx_busy = 1;
    lt_tx_ms = now;
    lt_tx_frames[want - 1u]++;
}

static void lt_poll(void)                         /* TIMER5 ISR (not nested in the render), every tick */
{
    uint32_t n, now = fm1_ms, c = lt_combo;
    if (lt_done) {
        lt_tx(now);                               /* lets go of D- */
        return;
    }
    fm1_uart1_rx_take();                          /* acknowledges the pendings */
    for (n = 0; n < LT_RING; n++) {               /* as um_drain: by content */
        uint32_t b = lt_ring[lt_rd];
        if (b == UM_EMPTY) {
            if (lt_ring[(lt_rd + 1u) & (LT_RING - 1u)] == UM_EMPTY)
                break;
            b = lt_ring[lt_rd];
        }
        lt_ring[lt_rd] = UM_EMPTY;
        lt_rd = (lt_rd + 1u) & (LT_RING - 1u);
        lt_st[c].bytes++;
        lt_byte(b, c, now);
    }
    if (now - lt_good_ms > LT_DWELL_MS && now - lt_combo_ms > LT_DWELL_MS) {
        if (lt_grp >= 0 && lt_miss < 6u) {        /* a pin + mode that worked: the server changed baud */
            lt_miss++;
            lt_config((uint32_t)lt_grp * 3u + (c % 3u + 1u) % 3u);
        } else {
            lt_grp = -1;
            lt_config((c + 1u) % LT_NC);          /* nothing here: every combo in turn */
        }
    }
    lt_tx(now);
}

static void lt_begin(uint32_t secs)               /* main loop (mg_poll) */
{
    if (lt_on)
        return;
    if (secs < 5u)
        secs = 5u;
    fm1_irq_off();
    fm1_usb_off();                                /* detached: the computer, if any, sees us unplugged */
    memset(lt_st, 0, sizeof lt_st);
    lt_srv_baud = 0;
    lt_done = 0;
    lt_tx_seq = 0;
    lt_tx_ms = 0;
    lt_tx_frames[0] = lt_tx_frames[1] = 0;
    lt_grp = -1;
    lt_miss = 0;
    lt_good_ms = fm1_ms;
    lt_end_ms = fm1_ms + secs * 1000u;
    lt_config(0);
    lt_on = 1;
    fm1_irq_on();
}
#endif /* MG_LINKTEST */

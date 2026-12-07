/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* MIDI IN on the TRS jack: PH8 -> input channel 1 -> UART1 RX, 31250 baud,
 * RX DMA into a 128-byte ring, polled from the TIMER5 ISR (no UART IRQ).
 * Built only with FELUCCA_UART=1. Channel messages go into midi_in_q next to
 * USB, as USB-MIDI packets (cable 0, CIN = status >> 4), so seq.c routes them by
 * channel as it does USB; clock and transport (F8 FA FB FC) are queued with cable 1 (seq.c: SYNC TRS);
 * other realtime, system common and SysEx are dropped.
 *
 * The ring is read by content, not by the DMA count: every slot the parser has
 * not yet been given holds UM_EMPTY, and the reader takes bytes until it meets
 * one. The count (HRXCNT, latched every poll) can miss a byte while the byte
 * itself is in the ring: the reader then stays one byte behind, so each message
 * ends only with the next byte (a note-off held until the next note). Following
 * the content cannot drift. (Fix from Felucca [Salt] 0.9-salt14 by ChanceTheMaker,
 * found by keremimo on an FM-1 with an Akai MPC Sample; GPL-3.0.) */
#include "../hal/fm1_uart.h"   /* registers; relative, so the host tests find it too */

#define UM_RING 128u
#define UM_EMPTY 0xFDu         /* undefined MIDI realtime byte: never sent, marks unwritten slots */
static volatile uint8_t um_ring[UM_RING] __attribute__((aligned(16)));
static struct {
    uint32_t rd, bytes, drops, msgs;
    uint8_t st, need, got, d0, sysex;
} um;

static void uart_midi_init(void)                   /* before timer5_start(): PORTH RMW */
{
    uint32_t i;
    for (i = 0; i < UM_RING; i++)
        um_ring[i] = UM_EMPTY;
    fm1_uart1_midi_init(um_ring, UM_RING);
}

static uint32_t um_len(uint32_t s)                 /* data bytes of a channel status */
{
    return (s & 0xE0u) == 0xC0u ? 1u : 2u;         /* Cx Dx: 1, else 2 */
}

/* (Magitrac build) the one SysEx taken from the jack: F0 7D 4D 47 ... F7, the MIDI setup (ui.c mg_apply). The bytes
 * after its header wait in mg_rx for the main loop; while one waits (mg_rx_n != 0) another is dropped */
#define MG_RX 16u
static volatile uint8_t mg_rx[MG_RX];
static volatile uint8_t mg_rx_n;
static uint8_t um_sx[3u + MG_RX];
static uint32_t um_sx_n;

/* a SysEx's bytes between F0 and F7: ours (7D 4D 47 ...) to the main loop (also the USB-C link's, link.c) */
static void um_sysex_take(const uint8_t *sx, uint32_t n)
{
    uint32_t i;
    if (n < 4u || n > 3u + MG_RX || sx[0] != 0x7Du || sx[1] != 0x4Du || sx[2] != 0x47u || mg_rx_n)
        return;
    for (i = 3; i < n; i++)
        mg_rx[i - 3u] = sx[i];
    RING_PUBLISH();
    mg_rx_n = (uint8_t)(n - 3u);
}

static void um_sysex_end(void)
{
    if (um_sx_n <= sizeof um_sx)
        um_sysex_take(um_sx, um_sx_n);
}

/* a whole message into midi_in_q as seq.c takes it (also the link's): realtime clock / transport with cable 1 (as the
 * jack's: SYNC TRS), a channel message as a USB-MIDI packet; anything else is dropped */
static void um_realtime(uint32_t b)
{
    if ((b == 0xF8u || b == 0xFAu || b == 0xFBu || b == 0xFCu) && mi_w - mi_r < MQ) {
        midi_in_q[mi_w % MQ] = 0x1Fu | b << 8;     /* (cable 1: from the TRS jack; seq.c mclk_event) */
        RING_PUBLISH();
        mi_w++;
    }
}

static void um_channel(uint32_t st, uint32_t d1, uint32_t d2)
{
    uint32_t pkt = (st >> 4) | st << 8 | d1 << 16 | d2 << 24;
    if (mi_w - mi_r < MQ) {
        midi_in_q[mi_w % MQ] = pkt;
        RING_PUBLISH();
        mi_w++;
        um.msgs++;
    } else {
        um.drops++;
    }
}

/* (Magitrac build) KEYS (link.c type 15): a channel message for the selected track, whatever its channel. Cable 2
 * marks it (USB's are cable 0, the jack's clock cable 1): seq.c keys_msg */
static void um_keys(uint32_t st, uint32_t d1, uint32_t d2)
{
    uint32_t pkt = 0x20u | (st >> 4) | st << 8 | d1 << 16 | d2 << 24;
    if (mi_w - mi_r < MQ) {
        midi_in_q[mi_w % MQ] = pkt;
        RING_PUBLISH();
        mi_w++;
        um.msgs++;
    } else {
        um.drops++;
    }
}

/* (Magitrac build) while the USB-C link is up (link.c) the same MIDI comes that way first: the jack's is parsed
 * (running status carries on when the link goes) but not delivered */
static volatile uint8_t um_mute;

static void um_byte(uint32_t b)
{
    if (b >= 0xF8u) {                              /* realtime: the state is kept; clock and transport */
        if (!um_mute)
            um_realtime(b);
        return;
    }
    if (b & 0x80u) {
        if (b == 0xF7u && um.sysex && !um_mute)
            um_sysex_end();
        um.sysex = b == 0xF0u;
        um_sx_n = 0;
        um.st = b < 0xF0u ? (uint8_t)b : 0;        /* system common/SysEx cancel running status */
        um.need = (uint8_t)um_len(b);
        um.got = 0;
        return;
    }
    if (um.sysex) {
        if (um_sx_n < sizeof um_sx)
            um_sx[um_sx_n] = (uint8_t)b;
        if (um_sx_n <= sizeof um_sx)                  /* (one past: too long, not ours) */
            um_sx_n++;
        return;
    }
    if (!um.st)
        return;
    if (um.need == 2u && !um.got) {
        um.d0 = (uint8_t)b;
        um.got = 1;
        return;
    }
    um.got = 0;
    if (um_mute)
        return;
    if (um.need == 2u)
        um_channel(um.st, um.d0, b);
    else
        um_channel(um.st, b, 0);
}

/* the bytes the DMA has written since the last call; a received UM_EMPTY (line
 * noise) is passed over once the byte after it has landed */
static void um_drain(void)
{
    uint32_t n;
    for (n = 0; n < UM_RING; n++) {
        uint32_t b = um_ring[um.rd];
        if (b == UM_EMPTY) {
            if (um_ring[(um.rd + 1u) & (UM_RING - 1u)] == UM_EMPTY)
                break;
            b = um_ring[um.rd];                    /* the DMA writes in order: this one has landed too */
        }
        um_ring[um.rd] = UM_EMPTY;
        um.rd = (um.rd + 1u) & (UM_RING - 1u);
        um.bytes++;
        um_byte(b);                                /* a UM_EMPTY is an unknown realtime byte: ignored */
    }
}

static void uart_midi_poll(void)                   /* TIMER5 ISR, same context as usb_poll */
{
    fm1_uart1_rx_take();                           /* acknowledges the pendings; the count is not used */
    um_drain();
}

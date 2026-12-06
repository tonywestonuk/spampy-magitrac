/* SPDX-License-Identifier: GPL-3.0-only */
/* SPAMPY visual page only.  The eleven inherited visualisers were removed. */
#define VIS_N 1u
static const char *const VIS_NAME[VIS_N] = {"OSCILLOSCOPE"};
/* vis_on, vis_shown_last, vis_name_t: ui_draw.c; vis_style: panel.c. */
#define VIS_FFT 512u
#include "scratch.h"
#define vis_l (main_scratch.vis[0])
#define vis_r (main_scratch.vis[1])
_Static_assert(sizeof main_scratch.vis[0] == VIS_FFT * sizeof(int16_t), "the scratch holds the snapshot");
static struct { int32_t scale; } vs;

static int vis_shown(void) { return vis_on && !ui.home && !ui.menu && cur_page()->scope == SC_TRK; }
static void vis_open(void)
{
    vis_on = 1;
    vis_name_t = 0;                         /* no OSCILLOSCOPE title over the artwork */
    ui.force = 1;
}
static void vis_update(void)
{
    uint32_t i, w = scope_w;
    int32_t peak = 0, target;
    for (i = 0; i < VIS_FFT; i++) {
        int32_t s;
        vis_l[i] = scope_buf[(w + i) & (SCOPE_N - 1u)];
        vis_r[i] = scope_bufr[(w + i) & (SCOPE_N - 1u)];
        s = vis_l[i] < 0 ? -vis_l[i] : vis_l[i];
        if (s > peak) peak = s;
    }
    target = peak < 1600 ? 1600 : peak;
    vs.scale += (target - vs.scale) / 5;
}

UI_SMALL static void vis_scope_title(void)
{
    static const char s[] = "SPAMPY 1.2";
    int32_t x = (240 - te_audiowide_w(s)) / 2;
    int32_t y;
    te_arcade_l(x, 3, s, RGB(0, 245, 255));
    /* Horizontal neon scanlines: the lettering keeps the FM-1 pixel font,
     * but gains the striped synthwave treatment without losing readability. */
    for (y = 6; y < 24; y += 4)
        cv_rect(0, y, 240, 2, RGB(5, 2, 18));
}
/* One-pixel cyan outline for each building.  The existing scene remains
 * untouched: this adds only the outer profile. */
UI_SMALL static void vis_scope_building_edge(int32_t x, int32_t y, int32_t w, int32_t h)
{
    uint16_t c = RGB(0, 225, 255);
    cv_line(x, y, x + w - 1, y, c);
    cv_line(x, y, x, y + h - 1, c);
    cv_line(x + w - 1, y, x + w - 1, y + h - 1, c);
}
/* OSCILLOSCOPE background: Miami Vice bay, drawn before the live trace/waterline. */
static void vis_scope_synthwave(void)
{
    int32_t x, y, d, sun_band, sun_fill;
    static uint8_t charging_was_on;
    static uint32_t charging_started;
    static const uint8_t SUN_FILL[4] = {0, 4, 7, 11};
    int charging = CHG_SHOWN;                           /* (Magitrac build) any charger, not only a computer */
    uint32_t base, phase;
    cv_rect(0, 0, 240, 240, RGB(5, 2, 18));
    /* The first lit sunset band is always the measured battery level.  USB
     * charging then climbs from that level to full, never from an unrelated
     * empty first bar. */
    base = SUN_FILL[batt_level()];
    if (charging && !charging_was_on)
        charging_started = fm1_ms;
    charging_was_on = (uint8_t)charging;
    if (charging) {
        phase = ((uint32_t)(fm1_ms - charging_started) / 350u) % 6u;
        sun_fill = (int32_t)(base + ((11u - base) * phase) / 5u);
    } else {
        sun_fill = (int32_t)base;
    }
    for (y = -36; y <= 36; y++)
        for (x = -36; x <= 36; x++) {
            d = x * x + y * y;
            if (d < 36 * 36) {
                uint16_t c;
                if (d >= 35 * 35)
                    c = RGB(255, 46, 178);            /* thin fuchsia sunset outline */
                else {
                    sun_band = (y + 36) / 7;
                    c = sun_band >= 11 - sun_fill ? ((sun_band & 1) ? RGB(255, 46, 178) : RGB(255, 126, 45))
                                                      : RGB(78, 27, 92);
                }
                cv_pset(120 + x, 98 + y, c);
            }
        }
    /* Simple Art Deco skyline around the bay. */
    cv_rect(0, 112, 22, 30, RGB(10, 13, 48));
    cv_rect(9, 92, 17, 50, RGB(12, 16, 58));
    cv_rect(20, 105, 17, 37, RGB(10, 13, 48));
    cv_rect(32, 114, 20, 28, RGB(10, 13, 48));
    cv_rect(45, 123, 18, 19, RGB(12, 16, 58));
    cv_rect(63, 128, 14, 14, RGB(10, 13, 48));
    cv_rect(77, 130, 13, 12, RGB(12, 16, 58));
    cv_rect(90, 135, 12, 7, RGB(10, 13, 48));
    cv_rect(137, 133, 13, 9, RGB(10, 13, 48));
    cv_rect(150, 128, 15, 14, RGB(12, 16, 58));
    cv_rect(176, 122, 18, 20, RGB(12, 16, 58));
    cv_rect(188, 111, 20, 31, RGB(10, 13, 48));
    cv_rect(204, 101, 17, 41, RGB(12, 16, 58));
    cv_rect(218, 88, 18, 54, RGB(10, 13, 48));
    cv_rect(234, 113, 6, 29, RGB(10, 13, 48));
    vis_scope_building_edge(0, 112, 22, 30);
    vis_scope_building_edge(9, 92, 17, 50);
    vis_scope_building_edge(20, 105, 17, 37);
    vis_scope_building_edge(32, 114, 20, 28);
    vis_scope_building_edge(45, 123, 18, 19);
    vis_scope_building_edge(63, 128, 14, 14);
    vis_scope_building_edge(77, 130, 13, 12);
    vis_scope_building_edge(90, 135, 12, 7);
    vis_scope_building_edge(137, 133, 13, 9);
    vis_scope_building_edge(150, 128, 15, 14);
    vis_scope_building_edge(176, 122, 18, 20);
    vis_scope_building_edge(188, 111, 20, 31);
    vis_scope_building_edge(204, 101, 17, 41);
    vis_scope_building_edge(218, 88, 18, 54);
    vis_scope_building_edge(234, 113, 6, 29);
    cv_line(10, 92, 10, 141, RGB(0, 225, 255));
    cv_line(14, 92, 14, 141, RGB(255, 45, 195));
    cv_line(220, 88, 220, 141, RGB(0, 225, 255));
    cv_line(224, 88, 224, 141, RGB(255, 45, 195));
    for (y = 116; y < 137; y += 9) {
        cv_rect(3, y, 7, 2, RGB(255, 48, 190));
        cv_rect(17, y, 4, 2, RGB(0, 225, 255));
        cv_rect(207, y, 6, 2, RGB(0, 225, 255));
        cv_rect(226, y, 7, 2, RGB(255, 48, 190));
    }
    /* The facades reach the two shoulders of the road. */
    cv_rect(0, 140, 63, 5, RGB(10, 13, 48));
    cv_rect(177, 140, 63, 5, RGB(10, 13, 48));
    /* Extra Art Deco windows bring the Miami skyline close to the road. */
    for (y = 123; y < 139; y += 7) {
        cv_rect(37, y, 5, 2, RGB(0, 220, 255));
        cv_rect(54, y, 4, 2, RGB(255, 44, 190));
        cv_rect(182, y, 4, 2, RGB(255, 44, 190));
        cv_rect(198, y, 5, 2, RGB(0, 220, 255));
    }
    cv_rect(66, 132, 7, 2, RGB(255, 44, 190));
    cv_rect(80, 134, 6, 2, RGB(0, 220, 255));
    cv_rect(93, 137, 5, 2, RGB(255, 44, 190));
    cv_rect(140, 136, 6, 2, RGB(0, 220, 255));
    cv_rect(154, 132, 8, 2, RGB(0, 220, 255));
    /* Fill the quieter facades as well: every window remains inside its
     * outlined building, so the skyline reads as a complete city at a glance. */
    cv_rect(12, 100, 3, 2, RGB(255, 44, 190));
    cv_rect(18, 106, 3, 2, RGB(0, 220, 255));
    cv_rect(12, 124, 3, 2, RGB(0, 220, 255));
    cv_rect(23, 111, 3, 2, RGB(255, 44, 190));
    cv_rect(28, 120, 3, 2, RGB(0, 220, 255));
    cv_rect(35, 118, 3, 2, RGB(255, 44, 190));
    cv_rect(43, 127, 3, 2, RGB(0, 220, 255));
    cv_rect(48, 134, 3, 2, RGB(255, 44, 190));
    cv_rect(66, 132, 3, 2, RGB(0, 220, 255));
    cv_rect(70, 137, 3, 2, RGB(255, 44, 190));
    cv_rect(80, 134, 3, 2, RGB(255, 44, 190));
    cv_rect(84, 138, 3, 2, RGB(0, 220, 255));
    cv_rect(93, 137, 3, 2, RGB(0, 220, 255));
    cv_rect(98, 138, 2, 2, RGB(255, 44, 190));
    cv_rect(140, 136, 3, 2, RGB(255, 44, 190));
    cv_rect(154, 132, 3, 2, RGB(255, 44, 190));
    cv_rect(159, 136, 3, 2, RGB(0, 220, 255));
    cv_rect(180, 126, 3, 2, RGB(0, 220, 255));
    cv_rect(187, 132, 3, 2, RGB(255, 44, 190));
    cv_rect(193, 116, 3, 2, RGB(0, 220, 255));
    cv_rect(199, 126, 3, 2, RGB(255, 44, 190));
    cv_rect(208, 108, 3, 2, RGB(255, 44, 190));
    cv_rect(214, 120, 3, 2, RGB(0, 220, 255));
    cv_rect(226, 100, 3, 2, RGB(0, 220, 255));
    cv_rect(230, 124, 3, 2, RGB(255, 44, 190));
    /* The tallest towers get denser vertical window columns. */
    cv_rect(18, 96, 3, 2, RGB(0, 220, 255));
    cv_rect(18, 102, 3, 2, RGB(255, 44, 190));
    cv_rect(18, 112, 3, 2, RGB(0, 220, 255));
    cv_rect(18, 120, 3, 2, RGB(255, 44, 190));
    cv_rect(18, 130, 3, 2, RGB(0, 220, 255));
    cv_rect(22, 99, 2, 2, RGB(255, 44, 190));
    cv_rect(22, 116, 2, 2, RGB(0, 220, 255));
    cv_rect(22, 134, 2, 2, RGB(255, 44, 190));
    cv_rect(208, 114, 3, 2, RGB(0, 220, 255));
    cv_rect(208, 124, 3, 2, RGB(255, 44, 190));
    cv_rect(208, 134, 3, 2, RGB(0, 220, 255));
    cv_rect(214, 105, 3, 2, RGB(255, 44, 190));
    cv_rect(214, 114, 3, 2, RGB(0, 220, 255));
    cv_rect(214, 130, 3, 2, RGB(255, 44, 190));
    cv_rect(226, 93, 3, 2, RGB(255, 44, 190));
    cv_rect(226, 108, 3, 2, RGB(0, 220, 255));
    cv_rect(226, 116, 3, 2, RGB(255, 44, 190));
    cv_rect(231, 96, 2, 2, RGB(0, 220, 255));
    cv_rect(231, 110, 2, 2, RGB(255, 44, 190));
    cv_rect(231, 132, 2, 2, RGB(0, 220, 255));
    /* The live oscilloscope trace is the road horizon; no separate horizon band. */
    /* Broad road lanes: they begin all across the horizon and diverge gently
     * to the lower edges.  This keeps the whole road filled without a dense
     * single-point fan under the sun. */
    cv_line(0, 147, 239, 147, RGB(0, 225, 255));
    cv_line(0, 151, 239, 151, RGB(0, 225, 255));
    cv_line(0, 157, 239, 157, RGB(0, 225, 255));
    cv_line(0, 166, 239, 166, RGB(0, 225, 255));
    cv_line(0, 179, 239, 179, RGB(0, 225, 255));
    cv_line(0, 197, 239, 197, RGB(0, 225, 255));
    cv_line(0, 220, 239, 220, RGB(0, 225, 255));
    for (x = 0; x <= 240; x += 24) {
        int32_t xb = 120 + (x - 120) * 3 / 2;
        cv_line(x, 145, xb, 239, RGB(0, 225, 255));
    }
    vis_scope_title();
}
static void vis_scope(void)
{
    uint32_t i0 = 0, i;
    int32_t py = 0;
    for (i = 1; i + 240u < VIS_FFT; i++)            /* a rising zero crossing: the wave stands still */
        if (vis_l[i - 1u] < 0 && vis_l[i] >= 0) {
            i0 = i;
            break;
        }
    vis_scope_synthwave();
    /* The scope's zero line is the bright horizon of the Miami road. */
    for (i = 0; i < 240u; i++) {
        int32_t y = 143 - vis_l[i0 + i] * 100 / (vs.scale ? vs.scale : 1);
        y = clamp(y, 2, 237);
        if (i) {
            cv_line((int32_t)i - 1, py, (int32_t)i, y, RGB(0, 245, 255));
        }
        py = y;
    }
}
/* One page only: SELECT no longer opens any inherited visualisation. */
static void vis_draw(void)
{
    uint32_t pass;
    if (!vis_shown_last || ui.force) {
        vis_shown_last = 1;
        lcd_fill(0, 0, 240, 240, C_BLACK);
    } else if (ui.frame & 1u) {
        return;
    }
    vis_update();
    for (pass = 0; pass < 2u; pass++) {
        cv_begin(240, 120, C_BLACK);
        cv_oy = -(int32_t)(pass * 120u);
        vis_scope();
        if (!pass && (vis_name_t || ui.msg_t)) {
            const char *s = ui.msg_t ? ui.msg : VIS_NAME[0];
            cv_rect(0, 0, 240, 20, C_BLACK);
            cv_text(120 - text_w(&FONT_TINY, s) / 2, 2, &FONT_TINY, s, C_WHITE);
        }
        cv_oy = 0;
        cv_blit(0, pass * 120u);
    }
    if (vis_name_t)
        vis_name_t--;
}
static void vis_select(int32_t s)
{
    (void)s;
}


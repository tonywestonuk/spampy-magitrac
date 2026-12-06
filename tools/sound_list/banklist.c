/* (Magitrac build) tools/sound_list: the FM-1 sounds by bank (engine) and program, from the real tables. Kept in step
 * with ui.c bank_resolve / bank_key by hand. */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define memset felucca_memset
#define memcpy felucca_memcpy
#define memcmp felucca_memcmp
#include "libc.c"
#undef memset
#undef memcpy
#undef memcmp
#include "felucca_tables.h"
static uint8_t user_flash[4][0x14000];
#define SMP_USER_XIP(k) (user_flash[(k) & 3u])
static struct { volatile uint32_t notes, buttons; } fm1_in;
static void fm1_irq_off(void) {}
static void fm1_irq_on(void) {}
#include "core.h"
#include "engines.c"
#include "bank_src.h"
static uint8_t bank_pi[NBANK], bank_ord[NBANK], bank_epos[NBANK], bank_ecnt[NENGINES];
static uint32_t bank_key(uint32_t i)
{
    uint32_t e = BANK[i].e % NENGINES;
    const preset_t *pr = bank_pi[i] == 0xFF ? 0 : preset_data(e, bank_pi[i]);
    return e * 65536u + (pr ? (uint32_t)(pr - ENGINES[e]->presets) : 255u) * 256u + i;
}
int main(int argc, char **argv)
{
    uint32_t i, k;
    for (i = 0; i < NBANK; i++) {
        bank_pi[i] = 0xFF;
        for (k = 0; k < preset_logical_limit(BANK[i].e); k++) {
            const preset_t *pr = preset_data(BANK[i].e % NENGINES, k);
            if (pr && str_eq(pr->name, BANK[i].name)) bank_pi[i] = (uint8_t)k;
        }
    }
    for (i = 0; i < NBANK; i++) {
        uint32_t ki = bank_key(i);
        for (k = i; k > 0 && bank_key(bank_ord[k - 1u]) > ki; k--) bank_ord[k] = bank_ord[k - 1u];
        bank_ord[k] = (uint8_t)i;
    }
    for (k = 0; k < NBANK; k++) { i = bank_ord[k]; bank_epos[i] = bank_ecnt[BANK[i].e % NENGINES]++; }
    /* (tools/sound_list/run.sh) one line per sound: bank (0-based) TAB prog (0-based) TAB name TAB kind TAB engine name TAB resolved */
    for (k = 0; k < NBANK; k++) {
        i = bank_ord[k];
        printf("%u\t%u\t%s\t%s\t%s\t%d\n", (unsigned)(BANK[i].e % NENGINES), (unsigned)bank_epos[i], BANK[i].name,
               BANK_KIND[BANK[i].kind], ENGINES[BANK[i].e % NENGINES]->name, bank_pi[i] != 0xFF);
    }
    return 0;
}

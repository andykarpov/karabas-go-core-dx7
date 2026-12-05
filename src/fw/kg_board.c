/* The keyboard and the mouse of the board (kg_mcu2: the USB boot report in KBD0 / KBD1, the mouse sums in MOUSE /
   WHEEL) as key events and a mouse state (kg_plat.h). karabas: after kg_board.c of core-ft2 (SDL events there). */
#include <string.h>
#include "kg_plat.h"
#include "mmio.h"

#define REP_DELAY_US 500000u
#define REP_RATE_US 40000u
#define KQ 32

/* the US layout of the usages 0x04..0x38: unshifted, shifted */
static const char us_lo[] = "abcdefghijklmnopqrstuvwxyz1234567890\r\x1b\b\t -=[]\\#;'`,./";
static const char us_hi[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()\r\x1b\b\t _+{}|~:\"~<>?";

static uint8_t last_rep[7];
static uint32_t last_n = 0xffffffffu;
static uint8_t mods;                     /* the modifier byte of the report (bit b = usage 0xE0 + b) */
static int rep_us;                       /* the usage that repeats (0: none) */
static uint64_t rep_at;
static kg_key_t q[KQ];
static unsigned qh, qt;
static int bw = 640, bh = 480;
static kg_mouse_t ms = { 320, 240, 0, 0 };

void kg_mouse_bounds(int w, int h) { bw = w; bh = h; if (ms.x >= w) ms.x = w - 1; if (ms.y >= h) ms.y = h - 1; }
const kg_mouse_t *kg_mouse(void) { return &ms; }

static void push(int type, int usage)
{
    kg_key_t k = { (uint8_t)type, (uint8_t)usage, mods, 0 };
    if (usage >= 0x04 && usage <= 0x38 && !(mods & 0xDD))   /* no Ctrl / Alt / GUI */
        k.ch = (mods & 0x22) ? us_hi[usage - 0x04] : us_lo[usage - 0x04];
    if (qt - qh < KQ) q[qt++ % KQ] = k;
}
int kg_key_get(kg_key_t *k)
{
    if (qh == qt) return 0;
    *k = q[qh++ % KQ];
    return 1;
}
static int has(const uint8_t *r, uint8_t u)
{
    for (int i = 1; i < 7; i++) if (r[i] == u) return 1;
    return 0;
}

static void keyboard(void)
{
    const uint32_t k1 = MMIO_KBD1, n = k1 >> 24;
    const uint64_t now = kg_time_us();
    if (n != last_n)
    {
        const uint32_t k0 = MMIO_KBD0;
        const uint8_t rep[7] = { (uint8_t)k0, (uint8_t)(k0 >> 8), (uint8_t)(k0 >> 16), (uint8_t)(k0 >> 24),
                                 (uint8_t)k1, (uint8_t)(k1 >> 8), (uint8_t)(k1 >> 16) };
        if (last_n == 0xffffffffu) memset(last_rep, 0, sizeof last_rep);
        last_n = n;
        for (int b = 0; b < 8; b++)
        {
            const int was = (last_rep[0] >> b) & 1, is = (rep[0] >> b) & 1;
            if (was == is) continue;
            mods = (uint8_t)(is ? mods | (1u << b) : mods & ~(1u << b));
            push(is ? KG_KEY_DOWN : KG_KEY_UP, 0xE0 + b);
        }
        if (rep[1] > 3 || rep[1] == 0)      /* usages 1..3: the error codes of a rollover */
        {
            for (int i = 1; i < 7; i++)
                if (last_rep[i] > 3 && !has(rep, last_rep[i]))
                {
                    push(KG_KEY_UP, last_rep[i]);
                    if (rep_us == last_rep[i]) rep_us = 0;
                }
            for (int i = 1; i < 7; i++)
                if (rep[i] > 3 && !has(last_rep, rep[i]))
                {
                    push(KG_KEY_DOWN, rep[i]);
                    rep_us = rep[i];
                    rep_at = now + REP_DELAY_US;
                }
            memcpy(last_rep, rep, sizeof rep);
        }
        else
            last_rep[0] = rep[0];
    }
    if (rep_us && now >= rep_at) { push(KG_KEY_REPEAT, rep_us); rep_at = now + REP_RATE_US; }
}

static void mouse(void)
{
    const uint32_t m = MMIO_MOUSE;   /* reading takes the wheel sum into WHEEL */
    const int dx = (int32_t)(m << 20) >> 20, dy = (int32_t)(m << 8) >> 20;
    ms.wheel = (int32_t)(MMIO_WHEEL << 20) >> 20;
    ms.x += dx; ms.y += dy;
    if (ms.x < 0) ms.x = 0; else if (ms.x >= bw) ms.x = bw - 1;
    if (ms.y < 0) ms.y = 0; else if (ms.y >= bh) ms.y = bh - 1;
    ms.buttons = (m >> 24) & 7;
}

void kg_input_poll(void)
{
    keyboard();
    mouse();
}

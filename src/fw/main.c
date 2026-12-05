/* Ф1: the SoC check of the DX7 core (docs/PLAN.md): the picture, the font, the palette, the hardware cursor, the
   keyboard, the mouse, the USB MIDI input and the engine tick (an interrupt every 64 samples) with its test tone.
   In the bench (ISS / Verilator, kg_bench) it draws a few frames, saves a shot and stops. */
#include <stdio.h>
#include <string.h>
#include "kg_plat.h"
#include "gfx.h"
#include "mmio.h"
#include "dx7_engine.h"

enum { C_BG, C_PANEL, C_TEXT, C_DIM, C_ACCENT, C_FRAME, C_OK };
static const uint32_t pal[] = { 0x101418, 0x1e252c, 0xd8dee4, 0x7c8894, 0xf0a030, 0x3a4652, 0x60c060 };

static volatile uint32_t ticks;
void kg_audio_irq(void) { DX7E(DX7E_ACK_OFS) = 0; ticks++; kg_midi_drain(); kg_midi_pump(); }

static void irq_on(void)
{
    __asm__ volatile ("csrw 0xBC0, %0" :: "r"(1u));    /* the external mask: interrupt 0 = the engine */
    __asm__ volatile ("csrs mie, %0" :: "r"(0x800u));  /* mie.MEIE */
    __asm__ volatile ("csrsi mstatus, 8");             /* mstatus.MIE */
}

/* an arrow: 2 bits a pixel, word 2 row + half (16 pixels each), pixel 0 in bits 1..0 (1 black, 2 white) */
static void cursor_arrow(void)
{
    static const char *a[] = {
        "B", "BB", "BWB", "BWWB", "BWWWB", "BWWWWB", "BWWWWWB", "BWWWWWWB", "BWWWWWWWB", "BWWWWWWWWB",
        "BWWWWWBBBB", "BWWBWWB", "BWB BWWB", "BB  BWWB", "B    BWWB", "     BWWB", "      BB", 0 };
    uint32_t bits[64];
    memset(bits, 0, sizeof bits);
    for (int y = 0; a[y]; y++)
        for (int x = 0; a[y][x]; x++)
        {
            const uint32_t v = a[y][x] == 'B' ? 1 : a[y][x] == 'W' ? 2 : 0;
            bits[2 * y + x / 16] |= v << (2 * (x % 16));
        }
    kg_cursor_image(bits);
}

static void row(int y, const char *label, const char *val)
{
    gfx_fill(160, y, SCR_W - 176, 16, C_PANEL);
    gfx_text(24, y, label, C_DIM, C_PANEL, FONT_N);
    gfx_text(160, y, val, C_TEXT, C_PANEL, FONT_N);
}

int main(void)
{
    for (unsigned i = 0; i < sizeof pal / sizeof pal[0]; i++) kg_palette((int)i, pal[i]);
    gfx_fill(0, 0, SCR_W, SCR_H, C_BG);
    gfx_fill(8, 8, SCR_W - 16, SCR_H - 16, C_PANEL);
    gfx_rect(8, 8, SCR_W - 16, SCR_H - 16, C_FRAME);
    gfx_text(24, 20, "DX7 x8", C_ACCENT, C_PANEL, FONT_B);
    gfx_text(88, 20, "- F1 SoC check", C_TEXT, C_PANEL, FONT_N);
    gfx_text(24, SCR_H - 32, "T: test tone on / off.  S: SysEx out.  OSD MIDI thru: MIDI in -> SAM2695.  Terminus 6x12: 0123456789 abc", C_DIM, C_PANEL, FONT_S);
    cursor_arrow();
    kg_mouse_bounds(SCR_W, SCR_H);

    const int bench = kg_bench();
    uint32_t ctrl = DX7E_RUN | (bench ? DX7E_TONE : 0);
    DX7E(DX7E_TICK_OFS) = 64;
    DX7E(DX7E_CTRL_OFS) = ctrl;
    irq_on();

    char midi[3 * 16 + 1] = "", buf[96], keyl[48] = "-";
    unsigned nmidi = 0, nsysex = 0, in_sysex = 0;
    for (uint32_t frame = 0;; frame++)
    {
        kg_input_poll();
        kg_key_t k;
        while (kg_key_get(&k))
        {
            if (k.type == KG_KEY_DOWN && (k.ch == 't' || k.ch == 'T')) { ctrl ^= DX7E_TONE; DX7E(DX7E_CTRL_OFS) = ctrl; }
            if (k.type == KG_KEY_DOWN && (k.ch == 's' || k.ch == 'S'))
            {   /* a SysEx to both outs: the DX7 voice dump request of channel 1 */
                static const uint8_t sx[] = { 0xF0, 0x43, 0x20, 0x00, 0xF7 };
                for (unsigned i = 0; i < sizeof sx; i++) kg_midi_out(sx[i], KG_MIDI_DIN | KG_MIDI_USB);
            }
            snprintf(keyl, sizeof keyl, "%s usage %02x mods %02x '%c'", k.type == KG_KEY_UP ? "up" : k.type == KG_KEY_REPEAT ? "rep" : "down",
                     k.usage, k.mods, k.ch ? k.ch : ' ');
        }
        for (int b; (b = kg_midi_in()) >= 0; nmidi++)
        {
            /* a SysEx goes back to the PC (the loop test of USB MIDI), the rest thru to MIDI_TX */
            if (b == 0xF0) in_sysex = 1;
            if (in_sysex) { kg_midi_out((uint8_t)b, KG_MIDI_USB); nsysex++; }
            else if ((MMIO_SW >> 8) & 1) kg_midi_out((uint8_t)b, KG_MIDI_DIN);   /* OSD MIDI thru: to the SAM2695 */
            if (b == 0xF7 || (in_sysex && b >= 0x80 && b != 0xF0 && b < 0xF8)) in_sysex = 0;
            if (strlen(midi) >= sizeof midi - 3) memmove(midi, midi + 3, strlen(midi + 3) + 1);
            snprintf(midi + strlen(midi), 4, "%02x ", (unsigned)(b & 0xff));
        }
        const kg_mouse_t *m = kg_mouse();
        kg_cursor_at(m->x, m->y, 1);

        const uint32_t smp = DX7E(DX7E_SMP_OFS), late = DX7E(DX7E_LATE_OFS);
        snprintf(buf, sizeof buf, "%lu (%lu ticks of 64, late %lu)", (unsigned long)smp, (unsigned long)ticks, (unsigned long)late);
        row(60, "engine", buf);
        row(80, "test tone", (ctrl & DX7E_TONE) ? "on (750 Hz square)" : "off");
        snprintf(buf, sizeof buf, "x %d y %d buttons %lu wheel %d", m->x, m->y, (unsigned long)m->buttons, m->wheel);
        row(100, "mouse", buf);
        row(120, "key", keyl);
        snprintf(buf, sizeof buf, "%u bytes, SysEx %u (echo to USB), lost in %lu out %lu", nmidi, nsysex, (unsigned long)kg_midi_lost(), (unsigned long)kg_midi_out_lost());
        row(140, "MIDI in", buf);
        row(160, "", midi[0] ? midi : "-");
        snprintf(buf, sizeof buf, "%lu", (unsigned long)frame);
        row(180, "frame", buf);

        if (bench && frame == 3)
        {
            kg_shot("f1");
            printf("F1 frames %lu samples %lu ticks %lu late %lu\n", (unsigned long)frame + 1, (unsigned long)smp,
                   (unsigned long)ticks, (unsigned long)late);
            kg_exit(0);
        }
        kg_vsync();
    }
}

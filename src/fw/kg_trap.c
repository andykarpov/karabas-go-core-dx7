/* The trap of the rv32 platform (crt0.S kg_trap_entry): VexRiscv traps on a misaligned load / store, and
   ft2-clone has a few (*(uint16_t *) on text in the help, the IT / FLAC loaders): emulated here byte by byte
   (lh lhu lw sh sw). Anything else: the cause on the console, stop. */
#include <stdio.h>
#include <stdint.h>
#include "mmio.h"

static void con(const char *s) { while (*s) { while (MMIO_STAT & 1) ; MMIO_UART = (uint8_t)*s++; } }
static void hex(uint32_t v) { char b[9]; for (int i = 7; i >= 0; i--) { b[i] = "0123456789abcdef"[v & 15]; v >>= 4; } b[8] = 0; con(b); }

uint32_t kg_trap_count;
void kg_audio_irq(void);

uint32_t kg_trap(uint32_t *x, uint32_t cause, uint32_t epc, uint32_t tval)
{
    if (cause & 0x80000000u)
    {   /* an interrupt: the external one = the voice engine (kg_drv.c); the interrupted instruction runs again */
        if ((cause & 0x7f) == 11) { kg_audio_irq(); return epc; }
    }
    const uint32_t in = *(const uint32_t *)epc;
    const uint32_t op = in & 0x7f, f3 = (in >> 12) & 7, rd = (in >> 7) & 31, rs2 = (in >> 20) & 31;
    volatile uint8_t *p = (volatile uint8_t *)tval;
    if (cause == 4 && op == 0x03 && (f3 == 1 || f3 == 5 || f3 == 2))
    {   /* load address misaligned */
        uint32_t v = p[0] | (p[1] << 8);
        if (f3 == 2) v |= ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
        else if (f3 == 1) v = (uint32_t)(int32_t)(int16_t)v;
        if (rd) x[rd] = v;
        kg_trap_count++;
        return epc + 4;
    }
    if (cause == 6 && op == 0x23 && (f3 == 1 || f3 == 2))
    {   /* store address misaligned */
        const uint32_t v = x[rs2];
        p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
        if (f3 == 2) { p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
        kg_trap_count++;
        return epc + 4;
    }
    con("\r\ntrap cause "); hex(cause); con(" pc "); hex(epc); con(" tval "); hex(tval); con(" ra "); hex(x[1]); con("\r\n");
    MMIO_EXIT = 0x80 | (cause & 0x7f);
    for (;;) ;
}

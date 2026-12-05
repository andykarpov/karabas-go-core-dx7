/* MMIO of the board (src/rtl/ft2_soc.v) and of the ISS (src/sim/iss.cpp): one map, one ft2.bin.
   Frame window (SRAM) at 0x00000000, SDRAM 32 MB at 0x10000000, MMIO at 0x80000000 (uncached). */
#pragma once
#include <stdint.h>
#define MMIO_REG(o) (*(volatile uint32_t *)(0x80000000u + (o)))
#define MMIO_UART     MMIO_REG(0x00) /* W: console byte (wait for STAT bit 0 = 0) */
#define MMIO_MARK     MMIO_REG(0x04) /* W: mark id: the ISS prints its counters since the last mark */
#define MMIO_EXIT     MMIO_REG(0x08) /* W: stop with this code */
#define MMIO_CYCLES   MMIO_REG(0x0c) /* R: clocks (ISS: modelled busy cycles), low 32 bits */
#define MMIO_STAT     MMIO_REG(0x10) /* R: bit 0 console output full, bit 1 console input waiting, bit 2 MIDI waiting, bit 3 DIN out full, bit 4 USB MIDI out full */
#define MMIO_UART_IN  MMIO_REG(0x14) /* R: next console byte, 0xffffffff none */
#define MMIO_KBD0     MMIO_REG(0x18) /* R: USB boot report { key3, key2, key1, modifiers } */
#define MMIO_KBD1     MMIO_REG(0x1c) /* R: { reports seen [7:0], key6, key5, key4 } */
#define MMIO_MOUSE    MMIO_REG(0x20) /* R: buttons 31..24, dy 23..12, dx 11..0 (sums, cleared; takes WHEEL) */
#define MMIO_WHEEL    MMIO_REG(0x24) /* R: wheel sum taken by the last MOUSE read (signed) */
#define MMIO_SW       MMIO_REG(0x28) /* R: OSD switches */
#define MMIO_FRAMES   MMIO_REG(0x2c) /* R: frames shown */
#define MMIO_US_LO    MMIO_REG(0x40) /* R: microseconds (ISS: time incl. idle), low; latches the high word */
#define MMIO_US_HI    MMIO_REG(0x44) /* R: the high word latched by the last MMIO_US_LO read */
#define MMIO_IDLE     MMIO_REG(0x48) /* W: the CPU sleeps this many microseconds (the write is acked after) */
#define MMIO_SHOT     MMIO_REG(0x4c) /* W: address of a name: the ISS saves the frame -> name.ppm */
#define MMIO_FRAME    MMIO_REG(0x50) /* W: wait for the end of the next picture (ISS: + frame statistics) */
#define MMIO_VBASE    MMIO_REG(0x54) /* W: the picture in the SRAM (halfword address) */
#define MMIO_CURSOR   MMIO_REG(0x58) /* W: bit 31 shown, 26..16 y, 10..0 x (signed, the top left) */
#define MMIO_PAGE_W   MMIO_REG(0x30) /* W: bit 31 the SRAM page of the CPU accesses to the window from byte address bits 21..2 */
#define MMIO_PAGE_V   MMIO_REG(0x34) /* W: bit 31 the SRAM page the video shows from row bits 8..0 (kg_pat.c) */
#define MMIO_MIDI_OUT MMIO_REG(0x3c) /* W: bits 7..0 a byte, bit 8 to DIN (MIDI_TX), bit 9 to USB MIDI (PORT 2 to the mcu) */
#define MMIO_MIDI_IN  MMIO_REG(0x38) /* R: the next byte of the USB MIDI keyboard (kg_mcu2 PORT 2), 0xffffffff none (pops) */
#define MMIO_SPI_DATA MMIO_REG(0x60) /* W: a byte to send (starts it); R: bit 8 busy, 7..0 the byte received */
#define MMIO_SPI_CS   MMIO_REG(0x64) /* W/R: chip selects, active low (bit 0 = the SD2 card) */
#define MMIO_SPI_DIV  MMIO_REG(0x68) /* W/R: the half period of SCK in clocks (75 MHz / (2 * (DIV + 1))) */
#define MMIO_PAL(i)   MMIO_REG(0x400 + 4 * (i))  /* W: palette entry i, RGB 23..0 */
#define MMIO_CUR(i)   MMIO_REG(0x800 + 4 * (i))  /* W: cursor word i (64 x 16 pixels of 2 bits) */
#define FB_ADDR       0x00010000u    /* the picture (640 x 480 32-bit pixels, the index in bits 31..24) in the frame window (not 0: NULL) */
#define FTAB_ADDR     0x11f00000u    /* the file table: 64 x { char name[56]; uint32 addr, size } */

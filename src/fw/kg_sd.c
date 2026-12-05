/* karabas: the SD2 card of the core on the SPI master (src/rtl/spi_master.v): spi.c + sd.c of
   xdemax/karabas-go-core-player 66455d9 (src/sw), MIT License (LICENSE.player-MIT), Copyright (c) 2024 Andy Karpov (the notice of that
   repo). Edits marked karabas: one file, the registers of src/fw/mmio.h (0x60 / 0x64 / 0x68), the card part rewritten (Ф2). */
#include <stdint.h>
#include "mmio.h"
#include "kg_sd.h"
#include <string.h>

/* karabas: the registers of ft2_soc */
#define R_SPI_DATA MMIO_SPI_DATA
#define R_SPI_CS   MMIO_SPI_CS
#define R_SPI_DIV  MMIO_SPI_DIV

void spi_div(uint16_t half_period) { R_SPI_DIV = half_period; }
void spi_cs(uint8_t mask) { R_SPI_CS = mask & 0x0F; }
int spi_busy(void) { return (R_SPI_DATA >> 8) & 1; }

uint8_t spi_xfer(uint8_t b) {
  while (R_SPI_DATA & 0x100) ;
  R_SPI_DATA = b;
  while (R_SPI_DATA & 0x100) ;
  return (uint8_t) R_SPI_DATA;
}

void spi_send(const uint8_t *p, int n) { while (n-- > 0) spi_xfer(*p++); }
void spi_recv(uint8_t *p, int n) { while (n-- > 0) *p++ = spi_xfer(0xFF); }
void spi_fill(uint8_t b, int n) { while (n-- > 0) spi_xfer(b); }

/* ---- sd.c: karabas: the card part rewritten for safe writes (Ф2, docs/PLAN.md "SD2: запись"); the init order,
   the command / R1 framing and the reads come from sd.c of the player.
   - CRC both ways: CMD59 turns the CRC check of the card on (every command carries its CRC7, every block written
     its CRC16: a block damaged on the wire is refused with "CRC error" instead of written); every block read is
     checked against its CRC16 and read again on a mismatch. Unchecked reads were the danger: a FAT or directory
     sector misread at 12.5 MHz and later written back by FatFs damages the volume.
   - Writes: a run of up to 32 blocks by CMD25 (one busy of the card for the run), then CMD13 (status), the run
     read back and compared; anything wrong: the run again block by block (CMD24, status, read back, 3 retries a
     block), then the writes stop (sd_wp) until the next init.
   - Writes only if the card checks CRCs: CMD59 accepted and a command with a wrong CRC7 refused (sd_init);
     else the volume is write protected. SDSC cards (byte addressing, never in the model): read only too.
   - Timeouts by the microsecond counter: the data token 100 ms, the busy of a write 500 ms (SD spec 250 ms). */

#define SD_CS spi_cs(0xF & ~(1 << SPI_CS_SD2))
#define SD_RELEASE() do { spi_cs(0xF); spi_xfer(0xFF); } while (0)
#define TRIES 3

static int hc = 0;               // block addressing (SDHC / SDXC)
static uint32_t nsec = 0;
static int crc_on = 0;           // the card checks CRCs (CMD59 accepted)
static int wp = 0;               // writes stopped after a failure (until sd_init)
static uint32_t n_retry = 0;     // retries since the init (sd_stats)
// the time (us) in sd_read / its data token waits / sd_write / its busy waits: the diagnostics of kg_busy.c
static uint32_t t_rd, t_tok, t_wr, t_busy;

static uint8_t crc7(const uint8_t *d, int n) {
  uint8_t crc = 0;
  for (int i = 0; i < n; i++)
    for (int b = 7; b >= 0; b--) {
      crc <<= 1;
      if (((d[i] >> b) & 1) ^ ((crc >> 7) & 1)) crc ^= 0x09;
    }
  return (uint8_t) ((crc << 1) | 1);
}

/* CRC16-CCITT (x^16 + x^12 + x^5 + 1, initial 0) of the data blocks */
static uint16_t crc16_tab[256];
static void crc16_init(void) {
  for (int i = 0; i < 256; i++) {
    uint16_t c = (uint16_t)(i << 8);
    for (int b = 0; b < 8; b++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    crc16_tab[i] = c;
  }
}
static uint16_t crc16(const uint8_t *d, int n) {
  uint16_t c = 0;
  for (int i = 0; i < n; i++) c = (uint16_t)((c << 8) ^ crc16_tab[(c >> 8) ^ d[i]]);
  return c;
}

static uint32_t now_us(void) { return MMIO_US_LO; }

// the next response byte: the card holds DO high until it answers (NCR: at most 8 bytes)
static uint8_t r1(void) {
  for (int i = 0; i < 16; i++) {
    uint8_t v = spi_xfer(0xFF);
    if (!(v & 0x80)) return v;
  }
  return 0xFF;
}

static uint8_t cmd(uint8_t c, uint32_t arg) {
  uint8_t b[6];
  b[0] = 0x40 | c;
  b[1] = arg >> 24; b[2] = arg >> 16; b[3] = arg >> 8; b[4] = arg;
  b[5] = crc7(b, 5);
  spi_send(b, 6);
  return r1();
}

// a data token, then 512 bytes and their CRC16: 0 good, 2 an error token, 3 no token, 4 a CRC mismatch
static int block_read(uint8_t *buf) {
  uint32_t t0 = now_us();
  for (;;) {
    uint8_t v = spi_xfer(0xFF);
    if (v == 0xFE) break;
    if (v != 0xFF) { t_tok += now_us() - t0; return 2; }
    if (now_us() - t0 > 100000u) { t_tok += now_us() - t0; return 3; }
  }
  t_tok += now_us() - t0;
  // pipelined (Ф2, the loads): the next byte is started as soon as one is in, and its CRC is done while the
  // next one shifts (spi_master holds the byte read until the next write)
  uint16_t c = 0;
  R_SPI_DATA = 0xFF;
  for (int i = 0; i < 512; i++) {
    while (R_SPI_DATA & 0x100) ;
    uint8_t b = (uint8_t)R_SPI_DATA;
    R_SPI_DATA = 0xFF;
    buf[i] = b;
    c = (uint16_t)((c << 8) ^ crc16_tab[(c >> 8) ^ b]);
  }
  while (R_SPI_DATA & 0x100) ;
  uint16_t got = (uint16_t)((R_SPI_DATA & 0xFF) << 8);
  got |= spi_xfer(0xFF);
  return got == c ? 0 : 4;
}

int sd_is_hc(void) { return hc; }
uint32_t sd_sectors(void) { return nsec; }
int sd_wp(void) { return wp; }
int sd_crc(void) { return crc_on; }
uint32_t sd_retries(void) { return n_retry; }
void sd_times(uint32_t t[4]) { t[0] = t_rd; t[1] = t_tok; t[2] = t_wr; t[3] = t_busy; }

int sd_init(void) {
  hc = 0;
  nsec = 0;
  crc_on = 0;
  wp = 0;
  if (!crc16_tab[1]) crc16_init();
  spi_div(93);                    // ~400 kHz
  spi_cs(0xF);
  spi_fill(0xFF, 10);

  uint8_t r = 0xFF;
  for (int i = 0; i < 3 && r != 0x01; i++) {
    SD_CS;
    r = cmd(0, 0);                // GO_IDLE_STATE
    SD_RELEASE();
  }
  if (r != 0x01) return 1;

  SD_CS;
  r = cmd(8, 0x1AA);              // SEND_IF_COND: v2 and the voltage
  uint8_t v2 = 0;
  if (r == 0x01) {
    uint8_t e[4];
    spi_recv(e, 4);
    v2 = (e[2] == 0x01 && e[3] == 0xAA);
  }
  SD_RELEASE();

  SD_CS;
  r = cmd(59, 1);                 // CRC_ON_OFF: on
  SD_RELEASE();
  crc_on = r <= 0x01;

  // ACMD41 until the card is out of idle (up to 1 s, the SD spec)
  uint32_t t0 = now_us();
  for (;;) {
    SD_CS;
    r = cmd(55, 0);
    if (r <= 0x01) r = cmd(41, v2 ? 0x40000000UL : 0);
    SD_RELEASE();
    if (r == 0x00) break;
    if (r > 0x01) return 2;
    if (now_us() - t0 > 1000000u) return 3;
  }

  SD_CS;
  r = cmd(58, 0);                 // READ_OCR: CCS bit 30 = block addressing
  if (r == 0x00) {
    uint8_t o[4];
    spi_recv(o, 4);
    hc = (o[0] >> 6) & 1;
  }
  SD_RELEASE();
  if (r != 0x00) return 4;

  if (!hc) {
    SD_CS;
    r = cmd(16, 512);             // SET_BLOCKLEN for the byte addressed cards
    SD_RELEASE();
    if (r != 0x00) return 5;
  }

  // the CRC check proven: a command with a wrong CRC7 must come back "CRC error" (R1 bit 3); a card that took
  // CMD59 but does not check stays read only (writes unprotected on the wire are what this driver refuses)
  if (crc_on) {
    uint8_t b[6] = { 0x40 | 13, 0, 0, 0, 0, 0 };
    b[5] = crc7(b, 5) ^ 0x02;
    SD_CS;
    spi_send(b, 6);
    r = r1();
    if (r == 0x00) spi_xfer(0xFF);          // R2 of a card that took it anyway
    SD_RELEASE();
    crc_on = r != 0xFF && (r & 0x08);
  }
  wp = !crc_on || !hc;            // SDSC (byte addresses, <= 2 GB): never modelled, read only

  spi_div(1);                     // 18.75 MHz (Ф2; SD default speed: up to 25 MHz; DIV 0 = 37.5 too fast)
  spi_cs(0xF);
  spi_fill(0xFF, 2);
  return 0;
}

static uint32_t baddr(uint32_t lba) { return hc ? lba : lba * 512; }

// count blocks from lba by CMD18 (one block: CMD17): 0 done, else the failure; *done = the blocks read good
// CMD12 (CS low): ends a CMD18, and a CMD25 after a rejected block (SD spec 7.3.3.1: not the stop token there)
static void stop_tran(void) {
  uint8_t b12[6] = { 0x40 | 12, 0, 0, 0, 0, 0 };   // STOP_TRANSMISSION
  b12[5] = crc7(b12, 5);
  spi_send(b12, 6);
  spi_xfer(0xFF);                  // the stuff byte (still data): not the response
  r1();
  uint32_t t0 = now_us();
  while (spi_xfer(0xFF) != 0xFF && now_us() - t0 < 500000u) ;
}

static int read_run(uint32_t lba, uint8_t *buf, uint32_t count, uint32_t *done) {
  *done = 0;
  SD_CS;
  if (count == 1) {
    uint8_t r = cmd(17, baddr(lba));
    int rc = r ? 10 : block_read(buf);
    SD_RELEASE();
    if (!rc) *done = 1;
    return rc;
  }
  uint8_t r = cmd(18, baddr(lba));   // READ_MULTIPLE_BLOCK
  if (r) { SD_RELEASE(); return 11; }
  int rc = 0;
  for (uint32_t i = 0; i < count; i++) {
    rc = block_read(buf + i * 512);
    if (rc) break;
    *done = i + 1;
  }
  stop_tran();
  SD_RELEASE();
  return rc;
}

static int sd_read_(uint32_t lba, uint8_t *buf, uint32_t count);
int sd_read(uint32_t lba, uint8_t *buf, uint32_t count) {
  uint32_t t0 = now_us();
  int rc = sd_read_(lba, buf, count);
  t_rd += now_us() - t0;
  return rc;
}
static int sd_read_(uint32_t lba, uint8_t *buf, uint32_t count) {
  int tries = 0;
  while (count) {
    uint32_t done;
    int rc = read_run(lba, buf, count, &done);
    lba += done; buf += done * 512; count -= done;
    if (!rc) continue;
    if (done) tries = 0;                 // progress: the retries count for the block that failed
    if (++tries > TRIES) return rc;
    n_retry++;
  }
  return 0;
}

// one block: 0 written (accepted, not busy, status clean), else the failure
static int write_one(uint32_t lba, const uint8_t *buf) {
  SD_CS;
  uint8_t r = cmd(24, baddr(lba));   // WRITE_BLOCK
  if (r) { SD_RELEASE(); return 30; }
  spi_xfer(0xFF);                    // NWR: a byte at least before the token
  spi_xfer(0xFE);
  for (int i = 0; i < 512; i++) {      // pipelined: the next byte goes as soon as the SPI is free
    while (R_SPI_DATA & 0x100) ;
    R_SPI_DATA = buf[i];
  }
  uint16_t c = crc16(buf, 512);
  spi_xfer((uint8_t)(c >> 8));
  spi_xfer((uint8_t)c);
  uint8_t d = 0xFF;
  for (int i = 0; i < 8 && (d & 0x11) != 0x01; i++) d = spi_xfer(0xFF);   // the data response xxx0sss1
  int rc = (d & 0x1F) == 0x05 ? 0 : (d & 0x1F) == 0x0B ? 31 : 32;      // accepted / CRC error / write error
  uint32_t t0 = now_us();
  while (spi_xfer(0xFF) != 0xFF)
    if (now_us() - t0 > 500000u) { SD_RELEASE(); return 33; }
  t_busy += now_us() - t0;
  SD_RELEASE();
  if (rc) return rc;
  SD_CS;
  r = cmd(13, 0);                    // SEND_STATUS: R2 = R1 + a status byte, both 0
  uint8_t s = spi_xfer(0xFF);
  SD_RELEASE();
  return (r || s) ? 34 : 0;
}

// a run of blocks by CMD25 (WRITE_MULTIPLE_BLOCK; Ф2: one busy of the card instead of one a block):
// 0 written (every block accepted, the stop token, status clean), else the failure
static int write_run(uint32_t lba, const uint8_t *buf, uint32_t count) {
  SD_CS;
  uint8_t r = cmd(25, baddr(lba));
  if (r) { SD_RELEASE(); return 50; }
  spi_xfer(0xFF);                    // NWR
  int rc = 0;
  for (uint32_t b = 0; b < count && !rc; b++, buf += 512) {
    spi_xfer(0xFC);                  // the data token of CMD25
    for (int i = 0; i < 512; i++) {
      while (R_SPI_DATA & 0x100) ;
      R_SPI_DATA = buf[i];
    }
    uint16_t c = crc16(buf, 512);
    spi_xfer((uint8_t)(c >> 8));
    spi_xfer((uint8_t)c);
    uint8_t d = 0xFF;
    for (int i = 0; i < 8 && (d & 0x11) != 0x01; i++) d = spi_xfer(0xFF);
    rc = (d & 0x1F) == 0x05 ? 0 : (d & 0x1F) == 0x0B ? 51 : 52;
    uint32_t t0 = now_us();
    while (spi_xfer(0xFF) != 0xFF)
      if (now_us() - t0 > 500000u) { rc = 53; break; }
    t_busy += now_us() - t0;
  }
  if (rc) stop_tran();               // a block rejected (or its busy too long): CMD12
  else {
    spi_xfer(0xFD);                  // all taken: the stop token, a byte, then the busy
    spi_xfer(0xFF);
    uint32_t t0 = now_us();
    while (spi_xfer(0xFF) != 0xFF)
      if (now_us() - t0 > 500000u) { SD_RELEASE(); return 54; }
    t_busy += now_us() - t0;
  }
  SD_RELEASE();
  SD_CS;
  r = cmd(13, 0);
  uint8_t st = spi_xfer(0xFF);
  SD_RELEASE();
  if (!rc && (r || st)) rc = 55;
  return rc;
}

#define RUN 32                       // blocks a run (the read back buffer: 16 KB)
static int sd_write_(uint32_t lba, const uint8_t *buf, uint32_t count);
int sd_write(uint32_t lba, const uint8_t *buf, uint32_t count) {
  uint32_t t0 = now_us();
  int rc = sd_write_(lba, buf, count);
  t_wr += now_us() - t0;
  return rc;
}
static int sd_write_(uint32_t lba, const uint8_t *buf, uint32_t count) {
  static uint8_t check[RUN * 512];
  if (wp) return 40;
  while (count) {
    uint32_t n = count < RUN ? count : RUN;
    // a run by CMD25, read back by CMD18 and compared; anything wrong: the run again block by block
    int rc = n > 1 ? write_run(lba, buf, n) : 1;
    if (!rc) rc = sd_read(lba, check, n);
    if (!rc && memcmp(check, buf, n * 512)) rc = 56;
    if (rc) {
      if (n > 1) n_retry++;
      for (uint32_t b = 0; b < n; b++) {
        int rb = 0;
        for (int t = 0; t <= TRIES; t++) {
          if (t) n_retry++;
          rb = write_one(lba + b, buf + b * 512);
          if (!rb) rb = sd_read(lba + b, check, 1);
          if (!rb && memcmp(check, buf + b * 512, 512)) rb = 35;   // read back: not what was written
          if (!rb) break;
        }
        if (rb) { wp = 1; return rb; }
      }
    }
    lba += n; buf += n * 512; count -= n;
  }
  return 0;
}

/* karabas: the SD2 card of the core: SPI master + SD in SPI mode (kg_sd.c, after the xdemax player core, MIT) */
#pragma once
#include <stdint.h>

#define SPI_CS_SD2 0
#define SPI_CS_FT  1
#define SPI_CS_ESP 3

void spi_div(uint16_t half_period);   // SCK = 75 MHz / (2 * (half_period + 1))
void spi_cs(uint8_t mask);            // the four CS lines, active low; 1 = deasserted
uint8_t spi_xfer(uint8_t b);          // one byte, the answer
void spi_send(const uint8_t *p, int n);
void spi_recv(uint8_t *p, int n);
void spi_fill(uint8_t b, int n);
int spi_busy(void);

int sd_init(void);                                     /* 0 ready */
int sd_read(uint32_t lba, uint8_t *buf, uint32_t count);  /* 0 done */
int sd_write(uint32_t lba, const uint8_t *buf, uint32_t count);
int sd_is_hc(void);
uint32_t sd_sectors(void);
int sd_wp(void);                                       /* writes stopped after a failure (until sd_init) */
int sd_crc(void);                                      /* the card checks CRCs (proven at init): writes allowed */
void sd_times(uint32_t t[4]);   /* us in sd_read, its token waits, sd_write, its busy waits (diagnostics) */
uint32_t sd_retries(void);                             /* blocks read / written again since the init */

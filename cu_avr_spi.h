/* ATmega644 master SPI register semantics (datasheet sections 16.2, 16.5).
 * Byte-level peripheral transport remains in cu_spi.c.
 *
 * Real ATmega644 silicon timing (verified on hardware at fosc/2):
 *   - RX completion (SPIF set, SPDR receive buffer latched) occurs after
 *     clocks cycles (16 at fosc/2), so OUT SPDR -> 16 gap cycles -> IN SPDR
 *     reads the freshly received byte.
 *   - The shift-register write-collision (WCOL) window extends through the
 *     final half-bit / shift-register release: back-to-back OUT SPDR requires
 *     17 gap cycles (18 clocks write-to-write at fosc/2). Writing SPDR with
 *     15 or 16 gap cycles (cycle == spi_end or spi_end + 1 at cu_avr_write_io,
 *     since out_tail advances cycle before writing I/O) sets WCOL and drops
 *     the write. The 2-cycle post-spi_end holdoff lives in an unused bit of
 *     spi_clear so cu_state_cpu_t keeps its existing savestate layout. */
#ifndef CU_AVR_SPI_H
#define CU_AVR_SPI_H
#include "cu_types.h"

#define CU_SPI_WCOL_TAIL 0x100U

static inline auint cu_avr_spi_status(cu_state_cpu_t *s)
{
 s->spi_clear = (s->spi_clear & CU_SPI_WCOL_TAIL) | (s->iors[CU_IO_SPSR] & 0xC0U);
 return s->iors[CU_IO_SPSR];
}

static inline void cu_avr_spi_access(cu_state_cpu_t *s)
{
 s->iors[CU_IO_SPSR] &= ~(s->spi_clear & 0xC0U);
 s->spi_clear &= CU_SPI_WCOL_TAIL;
}

static inline boole cu_avr_spi_busy(const cu_state_cpu_t *s)
{
 if (s->spi_tran) return TRUE;
 return ((s->spi_clear & CU_SPI_WCOL_TAIL) != 0U) &&
        (WRAP32(s->cycle - s->spi_end) < 2U);
}

static inline boole cu_avr_spi_start(cu_state_cpu_t *s, auint data)
{
 /* Reading SPSR then either reading OR writing SPDR clears observed flags.
  * A plain write must not clear a completion from an earlier transfer. */
 static const auint divisors[4] = {4U, 16U, 64U, 128U};
 auint clocks;
 cu_avr_spi_access(s);
 if (!(s->iors[CU_IO_SPCR] & 0x40U)) return FALSE;
 if (cu_avr_spi_busy(s)){
  s->iors[CU_IO_SPSR] |= 0x40U;
  return FALSE; /* Collision does not replace the active byte or its deadline. */
 }
 s->spi_clear &= ~CU_SPI_WCOL_TAIL;
 clocks = divisors[s->iors[CU_IO_SPCR] & 3U] * 8U;
 if (s->iors[CU_IO_SPSR] & 1U) clocks /= 2U;
 s->spi_tran = TRUE;
 s->spi_tx = data;
 s->spi_end = WRAP32(s->cycle + clocks);
 return TRUE;
}

static inline void cu_avr_spi_complete(cu_state_cpu_t *s)
{
 s->spi_tran = FALSE;
 s->spi_clear |= CU_SPI_WCOL_TAIL;
 s->iors[CU_IO_SPSR] |= 0x80U;
 s->iors[CU_IO_SPDR] = s->spi_rx;
}
#endif

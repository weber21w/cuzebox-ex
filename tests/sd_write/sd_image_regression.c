/*
** Raw SD card image (CUZEBOX_SD_IMAGE): a real card's bytes, read/write,
** instead of the generated FAT16 superfloppy. Small images are SDSC cards
** (byte-addressed commands); CUZEBOX_SD_SDHC=1 (or an image over 2 GiB) makes
** an SDHC card: OCR CCS, ACMD41 needs HCS, block-addressed commands.
** Without the variable the default virtual card is unchanged.
*/
#include "filesys.h"
#include "cu_vfat.h"
#include "cu_spisd.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define IMG_SECTORS 4096U /* 2 MiB */

static auint cycle;
static void byte(auint value){ cycle += 1024U; cu_spisd_recv(cycle - 1024U); cu_spisd_send(value, cycle); }
static auint out(void){ return cu_spisd_get_state()->data; }
static auint command(auint cmd, auint arg, auint crc)
{
 cu_spisd_cs_set(FALSE, cycle); byte(255U); cu_spisd_cs_set(TRUE, cycle);
 byte(0x40U | cmd); byte(arg >> 24); byte((arg >> 16) & 255U); byte((arg >> 8) & 255U); byte(arg & 255U); byte(crc); byte(255U);
 return out();
}
static auint ocr;
static auint r3_tail(void){ auint v = 0U, i; for (i = 0U; i < 4U; i++){ byte(255U); v = (v << 8) | out(); } return v; }

/* Bring the card up; returns TRUE when ACMD41 completed. */
static boole card_init(auint hcs)
{
 auint i;
 cu_spisd_reset(cycle);
 for (i = 0U; i < 10U; ++i) byte(255U);
 if (command(0, 0, 0x95U) != 1U) return FALSE;
 if (command(8, 0x1AAU, 0x87U) != 1U) return FALSE;
 (void)r3_tail();
 for (i = 0U; i < 4000U; ++i){
  (void)command(55, 0, 1);
  if (command(41, hcs, 1) == 0U) break;
  cycle += 28636U; /* 1 ms */
 }
 if (i == 4000U) return FALSE;
 if (command(58, 0, 1) != 0U) return FALSE;
 ocr = r3_tail();
 return TRUE;
}

static void read_block(auint arg, uint8* dst)
{
 auint i;
 assert(command(17, arg, 1) == 0U);
 for (i = 0U; i < 1000U; ++i){ byte(255U); if (out() == 0xFEU) break; }
 assert(i < 1000U);
 for (i = 0U; i < 512U; ++i){ byte(255U); dst[i] = (uint8)out(); }
 byte(255U); byte(255U); /* CRC16 */
}

static uint8 pattern(auint sector, auint i){ return (uint8)((sector * 7U) ^ (i * 13U) ^ (sector >> 8)); }

int main(void)
{
 char dir[] = "/tmp/cuzebox-sd-image-XXXXXX";
 char img[256], setpath[256];
 FILE* f;
 auint s, i;
 uint8 buf[512U];
 assert(mkdtemp(dir) != NULL);
 snprintf(img, sizeof(img), "%s/card.img", dir);
 f = fopen(img, "wb"); assert(f != NULL);
 for (s = 0U; s < IMG_SECTORS; s++){ for (i = 0U; i < 512U; i++){ buf[i] = pattern(s, i); } assert(fwrite(buf, 1U, 512U, f) == 512U); }
 fclose(f);

 /* Default: generated FAT16 superfloppy (boot sector at 0, 0x55AA). */
 unsetenv("CUZEBOX_SD_IMAGE"); unsetenv("CUZEBOX_SD_SDHC");
 snprintf(setpath, sizeof(setpath), "%s/", dir);
 filesys_setpath(setpath, NULL, 0);
 cu_vfat_reset();
 assert(cu_vfat_read(0x1FEU) == 0x55U && cu_vfat_read(0x1FFU) == 0xAAU && cu_vfat_read(0x36U) == 'F');

 /* Image: bytes served as-is, writes reach the file. */
 setenv("CUZEBOX_SD_IMAGE", img, 1);
 cu_vfat_reset();
 for (i = 0U; i < 512U; i++){ assert(cu_vfat_read(i) == pattern(0U, i)); }
 for (i = 0U; i < 512U; i++){ assert(cu_vfat_read((3000U << 9) + i) == pattern(3000U, i)); }
 assert(cu_vfat_read((IMG_SECTORS << 9)) == 0U); /* past the end */
 for (i = 0U; i < 512U; i++){ cu_vfat_write((200U << 9) + i, (i * 3U) & 255U); }
 for (i = 0U; i < 512U; i++){ assert(cu_vfat_read((200U << 9) + i) == ((i * 3U) & 255U)); }
 f = fopen(img, "rb"); assert(f != NULL);
 assert(fseek(f, 200L * 512L, SEEK_SET) == 0 && fread(buf, 1U, 512U, f) == 512U); fclose(f);
 for (i = 0U; i < 512U; i++){ assert(buf[i] == ((i * 3U) & 255U)); }
 assert(!cu_vfat_isaccessed()); /* no generated-FAT state for savestates */

 /* SDSC card over SPI: byte-addressed CMD17, OCR without CCS. */
 assert(card_init(0U) && (ocr & 0x40000000U) == 0U && (ocr & 0x80000000U) != 0U);
 read_block(1234U << 9, buf);
 for (i = 0U; i < 512U; i++){ assert(buf[i] == pattern(1234U, i)); }

 /* SDHC card: HCS required, CCS reported, block-addressed CMD17. */
 setenv("CUZEBOX_SD_SDHC", "1", 1);
 assert(!card_init(0U)); /* host without HCS never finishes ACMD41 */
 assert(card_init(0x40000000U) && (ocr & 0xC0000000U) == 0xC0000000U);
 read_block(1234U, buf);
 for (i = 0U; i < 512U; i++){ assert(buf[i] == pattern(1234U, i)); }
 read_block(4095U, buf);
 for (i = 0U; i < 512U; i++){ assert(buf[i] == pattern(4095U, i)); }

 /* Back to the default card. */
 unsetenv("CUZEBOX_SD_IMAGE"); unsetenv("CUZEBOX_SD_SDHC");
 cu_vfat_reset();
 assert(cu_vfat_read(0x1FEU) == 0x55U && cu_vfat_read(0x36U) == 'F');

 unlink(img); rmdir(dir);
 puts("sd_image_regression: PASS (raw image read/write, SDSC byte and SDHC block addressing)");
 return 0;
}

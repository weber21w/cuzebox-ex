/*
** The --sdhost card (cu_vfat2.c): a guest reads, creates, grows, renames and
** deletes files through FAT16 sectors, and the host folder must follow. Blocks
** which a real card would not program must change nothing.
*/
#include "cu_vfat2.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CSIZE VFAT2_CLU_SIZE

static char dir[600];

static char const *hp(char const *n)
{
 static char p[2][900];
 static unsigned i;
 i ^= 1U;
 snprintf(p[i], sizeof(p[i]), "%s/%s", dir, n);
 return p[i];
}

static long fsize(char const *n)
{
 struct stat st;
 return stat(hp(n), &st) ? -1L : (long)st.st_size;
}

static uint8 pat(unsigned seed, unsigned i){ return (uint8)(seed + (i * 13U) + (i >> 9)); }

static void host_put(char const *n, unsigned seed, unsigned len)
{
 FILE *f = fopen(hp(n), "wb");
 unsigned i;
 assert(f != NULL);
 for (i = 0U; i < len; ++i){ fputc(pat(seed, i), f); }
 assert(fclose(f) == 0);
}

static void host_is(char const *n, unsigned seed, unsigned len)
{
 FILE *f = fopen(hp(n), "rb");
 unsigned i;
 if (fsize(n) != (long)len){ fprintf(stderr, "%s: %ld bytes, expected %u\n", n, fsize(n), len); }
 assert(f != NULL && fsize(n) == (long)len);
 for (i = 0U; i < len; ++i){ assert(fgetc(f) == pat(seed, i)); }
 fclose(f);
}

static void rd(auint base, uint8 *b)
{
 auint i;
 assert(cu_vfat2_read_begin(base >> 9) == 0xFEU);
 for (i = 0U; i < 512U; ++i){ b[i] = (uint8)cu_vfat2_read(base + i); }
}

static auint wr(auint base, uint8 const *b, boole crcok)
{
 auint i;
 for (i = 0U; i < 512U; ++i){ cu_vfat2_write(base + i, b[i]); }
 return cu_vfat2_write_end(crcok) & 0x1FU;
}

static void idle(void){ unsigned i; for (i = 0U; i < 200U; ++i){ cu_vfat2_frametick(); } }

static auint clus(auint c){ return VFAT2_DATA + ((c - 2U) * CSIZE); }

static auint fat_get(auint c)
{
 uint8 b[512];
 rd(VFAT2_FAT0 + ((c * 2U) & ~511U), b);
 return b[(c * 2U) & 511U] | ((auint)b[((c * 2U) & 511U) + 1U] << 8);
}

static void fat_set(auint c, auint v)
{
 uint8 b[512];
 auint k;
 for (k = 0U; k < 2U; ++k){
  auint s = (k ? VFAT2_FAT1 : VFAT2_FAT0) + ((c * 2U) & ~511U);
  rd(s, b);
  b[(c * 2U) & 511U] = (uint8)v;
  b[((c * 2U) & 511U) + 1U] = (uint8)(v >> 8);
  assert(wr(s, b, TRUE) == 0x05U);
 }
}

static auint fat_free(void)
{
 auint c = 2U;
 while (fat_get(c) != 0U){ ++c; }
 return c;
}

/* Finds a directory entry by its 8.3 name, or a free one with NULL */
static auint ent(char const *n83, uint8 *b, auint *off)
{
 auint s, o;
 for (s = 0U; s < VFAT2_ROOT_SIZE * 32U; s += 512U){
  rd(VFAT2_ROOT + s, b);
  for (o = 0U; o < 512U; o += 32U){
   if (n83 ? (memcmp(b + o, n83, 11U) == 0) : (b[o] == 0U || b[o] == 0xE5U)){ *off = o; return VFAT2_ROOT + s; }
  }
 }
 return 0U;
}

static void set_ent(uint8 *e, char const *n83, auint c, auint size)
{
 memset(e, 0, 32U);
 memcpy(e, n83, 11U);
 e[11] = 0x20U;
 e[26] = (uint8)c; e[27] = (uint8)(c >> 8);
 e[28] = (uint8)size; e[29] = (uint8)(size >> 8); e[30] = (uint8)(size >> 16);
}

static void put_data(auint c, unsigned seed, unsigned from, unsigned len)
{
 uint8 b[512];
 unsigned o, i;
 for (o = 0U; o < len; o += 512U){
  for (i = 0U; i < 512U; ++i){ b[i] = pat(seed, from + o + i); }
  assert(wr(clus(c) + o, b, TRUE) == 0x05U);
 }
}

int main(void)
{
 char tmp[] = "/tmp/cuzebox-sdhost-XXXXXX";
 char game[600];
 uint8 b[512], b2[512];
 auint s, o, c, c2, i, n;

 assert(mkdtemp(tmp) != NULL);
 snprintf(game, sizeof(game), "%s/game.uze", tmp);
 snprintf(dir, sizeof(dir), "%s/card", tmp);
 assert(mkdir(dir, 0700) == 0);
 host_put("READ.BIN", 3U, 70000U);
 host_put("KEEP.BIN", 9U, 1000U);
 host_put("GONE.BIN", 5U, 600U);

 cu_vfat2_init(game, "card");
 cu_vfat2_reset();

 /* Read across three clusters */
 s = ent("READ    BIN", b, &o); assert(s != 0U);
 assert((b[o + 28U] | (b[o + 29U] << 8) | (b[o + 30U] << 16)) == 70000);
 c = b[o + 26U] | ((auint)b[o + 27U] << 8);
 for (n = 0U; n < 70000U; n += 512U){
  if (n != 0U && (n % CSIZE) == 0U){ c = fat_get(c); assert(c >= 2U && c < 0xFFF0U); }
  rd(clus(c) + (n % CSIZE), b2);
  for (i = 0U; i < 512U && n + i < 70000U; ++i){ assert(b2[i] == pat(3U, n + i)); }
 }
 assert(fat_get(c) >= 0xFFF8U);

 /* Create, FatFs order: data, FAT, then the directory entry */
 c = fat_free(); fat_set(c, 0xFFFFU);
 put_data(c, 21U, 0U, 1024U);
 s = ent(NULL, b, &o); set_ent(b + o, "NEW     DAT", c, 1000U); assert(wr(s, b, TRUE) == 0x05U);
 assert(fsize("NEW.DAT") == -1L);        /* Not before the bus is quiet */
 idle(); host_is("NEW.DAT", 21U, 1000U);

 /* Grow into a second cluster */
 c2 = fat_free(); fat_set(c2, 0xFFFFU); fat_set(c, c2);
 put_data(c, 21U, 0U, CSIZE); put_data(c2, 21U, CSIZE, 1024U);
 s = ent("NEW     DAT", b, &o); set_ent(b + o, "NEW     DAT", c, CSIZE + 700U); assert(wr(s, b, TRUE) == 0x05U);
 idle(); host_is("NEW.DAT", 21U, CSIZE + 700U);

 /* Rename keeps the data; delete removes only that file */
 s = ent("NEW     DAT", b, &o); memcpy(b + o, "MOVED   DAT", 11U); assert(wr(s, b, TRUE) == 0x05U);
 idle(); assert(fsize("NEW.DAT") == -1L); host_is("MOVED.DAT", 21U, CSIZE + 700U);
 s = ent("GONE    BIN", b, &o); c2 = b[o + 26U] | ((auint)b[o + 27U] << 8);
 b[o] = 0xE5U; assert(wr(s, b, TRUE) == 0x05U); fat_set(c2, 0U);
 idle(); assert(fsize("GONE.BIN") == -1L);

 /* Refused: a bad CRC, a block cut short, a subdirectory */
 s = ent("KEEP    BIN", b, &o); c2 = b[o + 26U] | ((auint)b[o + 27U] << 8);
 memset(b2, 0xEE, sizeof(b2));
 assert(wr(clus(c2), b2, FALSE) == 0x0BU);
 for (i = 0U; i < 100U; ++i){ cu_vfat2_write(clus(c2) + i, 0xEEU); }
 cu_vfat2_write_abort();
 s = ent(NULL, b, &o); set_ent(b + o, "SUBDIR     ", 0U, 0U); b[o + 11U] = 0x10U;
 assert(wr(s, b, TRUE) != 0x05U);
 idle(); host_is("KEEP.BIN", 9U, 1000U); host_is("READ.BIN", 3U, 70000U);

 /* A write just before exit is saved, and a reset shows the same card */
 put_data(c2, 77U, 0U, 1024U);
 cu_vfat2_reset(); host_is("KEEP.BIN", 77U, 1000U);
 assert(ent("MOVED   DAT", b, &o) != 0U && ent("GONE    BIN", b, &o) == 0U);
 c2 = 0U; s = ent("KEEP    BIN", b, &o); c2 = b[o + 26U] | ((auint)b[o + 27U] << 8);
 put_data(c2, 55U, 0U, 1024U);
 cu_vfat2_quit(); host_is("KEEP.BIN", 55U, 1000U); host_is("MOVED.DAT", 21U, CSIZE + 700U);

 assert(!unlink(hp("READ.BIN")) && !unlink(hp("KEEP.BIN")) && !unlink(hp("MOVED.DAT")));
 /* A deleted file stays recoverable */
 host_is(".uzetrash/GONE.BIN", 5U, 600U);
 assert(!unlink(hp(".uzetrash/GONE.BIN")) && !rmdir(hp(".uzetrash")) && !rmdir(dir) && !rmdir(tmp));
 puts("PASS: --sdhost card read, create, grow, rename, delete, refused blocks, reset and exit");
 return 0;
}

/* Multi-cluster writes in the order UzeFS does them, and importing a folder
** which does not fit on the card. */
#include "filesys.h"
#include "cu_vfat.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define ROOT_BASE 0x040200U
#define CL_BYTES  0x8000U

static cu_state_vfat_t *vs;

static unsigned cl_pos(unsigned cl){ return CU_VFAT_SYS_SIZE + (cl - 2U) * CL_BYTES; }
static void read_sector(unsigned pos, unsigned char *b){ unsigned i; for (i = 0; i < 512; i++) b[i] = (unsigned char)cu_vfat_read(pos + i); }
static void write_fill(unsigned pos, unsigned char v){ unsigned i; for (i = 0; i < 512; i++) cu_vfat_write(pos + i, v); }
static void fat_set(unsigned cl, unsigned v)
{
 cu_vfat_write(0x200U + cl * 2U, v & 255U); cu_vfat_write(0x201U + cl * 2U, v >> 8);
 cu_vfat_write(0x20200U + cl * 2U, v & 255U); cu_vfat_write(0x20201U + cl * 2U, v >> 8);
}
static unsigned free_cluster(void)
{
 unsigned cl;
 for (cl = 2; cl < 0xFFF0U; cl++) if (!vs->sys[0x200U + cl * 2U] && !vs->sys[0x201U + cl * 2U]) return cl;
 assert(!"no free cluster"); return 0;
}
static int root_slot(const char *name)
{
 int i;
 for (i = 0; i < (int)CU_VFAT_ROOT_SIZE; i++) if (strcmp(vs->hnames[i], name) == 0) return i;
 return -1;
}
static void set_entry(unsigned slot, unsigned start, unsigned size)
{
 unsigned char e[32]; unsigned i, pos = ROOT_BASE + slot * 32U, last = (pos & ~0x1FFU) | 0x1FFU;
 memset(e, 0, sizeof(e)); memcpy(e, "SONG    UZT", 11); e[11] = 0x20;
 e[26] = start & 255; e[27] = start >> 8;
 e[28] = size & 255; e[29] = (size >> 8) & 255; e[30] = (size >> 16) & 255;
 for (i = 0; i < 32; i++) cu_vfat_write(pos + i, e[i]);
 cu_vfat_write(last, vs->sys[last]);
}
static int host_byte(const char *path, long pos)
{
 FILE *f = fopen(path, "rb"); int c; assert(f); assert(fseek(f, pos, SEEK_SET) == 0); c = fgetc(f); fclose(f); return c;
}
static void make_file(const char *dir, const char *name, long size)
{
 char p[1024]; FILE *f; snprintf(p, sizeof(p), "%s/%s", dir, name);
 f = fopen(p, "wb"); assert(f); assert(ftruncate(fileno(f), size) == 0); fclose(f);
}

static void test_growth(void)
{
 char dir[] = "/tmp/cuzebox-growth-XXXXXX", p[1024];
 unsigned char sec[512];
 unsigned c0, c1, i, slot = 5;
 assert(mkdtemp(dir)); snprintf(p, sizeof(p), "%s/", dir); filesys_setpath(p, NULL, 0);
 filesys_set_sd_allow_new_files(TRUE);
 cu_vfat_reset(); vs = cu_vfat_get_state();
 c0 = free_cluster(); fat_set(c0, 0xFFFF); set_entry(slot, c0, 0);
 for (i = 0; i < 64; i++) write_fill(cl_pos(c0) + i * 512U, 0x11);
 /* First sector of the next cluster goes out before the FAT link... */
 c1 = free_cluster(); write_fill(cl_pos(c1), 0xAA);
 fat_set(c1, 0xFFFF); fat_set(c0, c1);
 read_sector(cl_pos(c1), sec); assert(sec[0] == 0xAA && sec[511] == 0xAA); /* and is readable after it */
 /* ...then is rewritten as part of the file. */
 write_fill(cl_pos(c1), 0xBB); write_fill(cl_pos(c1) + 512U, 0xCC);
 read_sector(cl_pos(c1), sec); assert(sec[0] == 0xBB);
 set_entry(slot, c0, CL_BYTES + 1024U); filesys_flushall();
 snprintf(p, sizeof(p), "%s/song.uzt", dir);
 assert(host_byte(p, 0) == 0x11 && host_byte(p, CL_BYTES - 1) == 0x11);
 assert(host_byte(p, CL_BYTES) == 0xBB && host_byte(p, CL_BYTES + 511) == 0xBB);
 assert(host_byte(p, CL_BYTES + 512) == 0xCC);
 /* Sectors written only before linking still reach the file. */
 c0 = c1; c1 = free_cluster(); write_fill(cl_pos(c1), 0xDD);
 fat_set(c1, 0xFFFF); fat_set(c0, c1);
 i = vs->sys[ROOT_BASE + slot * 32U + 26U] | (vs->sys[ROOT_BASE + slot * 32U + 27U] << 8);
 set_entry(slot, i, 2U * CL_BYTES + 512U); filesys_flushall();
 assert(host_byte(p, 2L * CL_BYTES) == 0xDD && host_byte(p, CL_BYTES) == 0xBB);
}

static void test_import(void)
{
 char dir[] = "/tmp/cuzebox-import-XXXXXX", p[1100], n[64];
 unsigned i;
 assert(mkdtemp(dir));
 snprintf(p, sizeof(p), "%s/sub", dir); assert(mkdir(p, 0777) == 0);
 snprintf(p, sizeof(p), "%s/.git", dir); assert(mkdir(p, 0777) == 0);
 snprintf(p, sizeof(p), "%s/sub", dir); make_file(p, "huge.bin", 2000L * 1024 * 1024);
 make_file(dir, "movie1.iso", 1900L * 1024 * 1024);
 make_file(dir, "movie2.iso", 1900L * 1024 * 1024);
 for (i = 0; i < 700; i++){ snprintf(n, sizeof(n), "junk%03u.txt", i); make_file(dir, n, 10); }
 make_file(dir, "game.uze", 300000);
 snprintf(p, sizeof(p), "%s/game.uze", dir); filesys_setpath(p, NULL, 0);
 cu_vfat_reset(); vs = cu_vfat_get_state();
 assert(root_slot("game.uze") == 0);
 assert(root_slot(".git") < 0);

 /* Everything fits except the subfolder: files keep host order and all get on. */
 for (i = 0; i < 700; i++){ snprintf(p, sizeof(p), "%s/junk%03u.txt", dir, i); unlink(p); }
 snprintf(p, sizeof(p), "%s/movie2.iso", dir); unlink(p);
 cu_vfat_reset(); vs = cu_vfat_get_state();
 assert(root_slot("game.uze") >= 0 && root_slot("movie1.iso") >= 0);
 /* Room is left for saves. */
 assert(free_cluster() < 0xFFF0U - 1000U);
}

/* Names alike in 8.3 form, and leaving subfolders off. */
static void test_options(void)
{
 char dir[] = "/tmp/cuzebox-option-XXXXXX", p[1100], n[64];
 unsigned i;
 assert(mkdtemp(dir));
 snprintf(p, sizeof(p), "%s/sub", dir); assert(mkdir(p, 0777) == 0);
 make_file(p, "inner.dat", 10);
 for (i = 1; i < 20; i++){ snprintf(n, sizeof(n), "labscape(%u).uze", i); make_file(dir, n, 100); }
 make_file(dir, "labscape.uze", 100);
 for (i = 20; i < 40; i++){ snprintf(n, sizeof(n), "labscape(%u).uze", i); make_file(dir, n, 100); }
 snprintf(p, sizeof(p), "%s/labscape.uze", dir); filesys_setpath(p, NULL, 0);
 cu_vfat_reset(); vs = cu_vfat_get_state();
 assert(root_slot("labscape.uze") == 0 && root_slot("labscape(7).uze") > 0);
 assert(root_slot("sub") > 0 && !cu_vfat_subfolders_hidden());
 cu_vfat_set_subfolders(FALSE);
 assert(root_slot("sub") > 0 && !cu_vfat_subfolders_hidden()); /* Only from the next reset */
 cu_vfat_reset(); vs = cu_vfat_get_state();
 assert(root_slot("sub") < 0 && root_slot("labscape.uze") == 0 && cu_vfat_subfolders_hidden());
 cu_vfat_set_subfolders(TRUE); cu_vfat_reset(); vs = cu_vfat_get_state();
 assert(root_slot("sub") > 0 && !cu_vfat_subfolders_hidden());
}

int main(void)
{
 test_growth();
 test_import();
 test_options();
 printf("growth_import_regression: PASS\n");
 return 0;
}

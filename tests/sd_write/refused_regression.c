/*
** SdAllowNewFiles=0 (issue #41): a program saves a new file, grows an
** existing one, or links a new name to an existing file's clusters. The host
** folder must not change beyond the existing files' current extent, but the
** program must read back exactly what it wrote (the card keeps refused data
** in memory for the session), and the user is told which file was not saved.
** If the user then allows new files, the held data is saved to the host.
*/
#include "filesys.h"
#include "cu_vfat.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define ROOT_BASE    0x040200U
#define DATA_SECTOR  (CU_VFAT_SYS_SIZE >> 9)
#define CLUSTER_SECS 64U

static char notices[16][256];
static unsigned notice_count;

static void on_notice(char const *file, char const *msg)
{
 assert((file != NULL) && (strstr(msg, file) != NULL));
 if (notice_count < 16U){ snprintf(notices[notice_count++], sizeof(notices[0]), "%s", msg); }
}

static int noticed(char const *name)
{
 unsigned i;
 for (i = 0; i < notice_count; ++i){ if (strstr(notices[i], name) != NULL) return 1; }
 return 0;
}

static long long fsize(const char *path)
{
 struct stat st;
 if (stat(path, &st) != 0) return -1;
 return (long long)st.st_size;
}

static void must_write_file(const char *path, const unsigned char *data, size_t len)
{
 FILE *f = fopen(path, "wb");
 assert(f != NULL);
 assert(fwrite(data, 1, len, f) == len);
 fclose(f);
}

static void read_file(const char *path, unsigned char *data, size_t len)
{
 FILE *f = fopen(path, "rb");
 assert(f != NULL);
 assert(fread(data, 1, len, f) == len);
 fclose(f);
}

static unsigned find_slot(const char *host)
{
 cu_state_vfat_t *st = cu_vfat_get_state();
 unsigned i;
 for (i = 0; i < CU_VFAT_ROOT_SIZE; ++i){ if (strcmp(st->hnames[i], host) == 0) return i; }
 assert(!"slot not found");
 return 0;
}

static unsigned free_slot(void)
{
 cu_state_vfat_t *st = cu_vfat_get_state();
 unsigned i;
 for (i = 0; i < CU_VFAT_ROOT_SIZE; ++i){ if (st->sys[ROOT_BASE + i * 32U] == 0) return i; }
 assert(!"no free slot");
 return 0;
}

static unsigned char *entry(unsigned id){ return &cu_vfat_get_state()->sys[ROOT_BASE + id * 32U]; }
static unsigned entry_start(unsigned id){ unsigned char *e = entry(id); return e[26] | (e[27] << 8); }

static void set_entry(unsigned id, const char *name83, unsigned start, unsigned size)
{
 unsigned char *e = entry(id);
 memset(e, 0, 32);
 memcpy(e, name83, 11);
 e[11] = 0x20;
 e[26] = start & 0xFF; e[27] = (start >> 8) & 0xFF;
 e[28] = size & 0xFF; e[29] = (size >> 8) & 0xFF; e[30] = (size >> 16) & 0xFF; e[31] = (size >> 24) & 0xFF;
}

/* The guest writes the last byte of the root sector, which commits it. */
static void commit(unsigned id)
{
 unsigned last = ((ROOT_BASE + id * 32U) & ~0x1FFU) + 0x1FFU;
 cu_vfat_write(last, cu_vfat_get_state()->sys[last]);
}

static unsigned fat_get(unsigned cl)
{
 cu_state_vfat_t *st = cu_vfat_get_state();
 return st->sys[0x200 + cl * 2] | (st->sys[0x201 + cl * 2] << 8);
}

static void fat_set(unsigned cl, unsigned v)
{
 cu_vfat_write(0x200 + cl * 2, v & 0xFF); cu_vfat_write(0x201 + cl * 2, (v >> 8) & 0xFF);
 cu_vfat_write(0x20200 + cl * 2, v & 0xFF); cu_vfat_write(0x20201 + cl * 2, (v >> 8) & 0xFF);
}

static unsigned alloc_cluster(void)
{
 unsigned cl;
 for (cl = 2; cl < 0xFFF0; ++cl){ if (fat_get(cl) == 0){ fat_set(cl, 0xFFFF); return cl; } }
 assert(!"card full");
 return 0;
}

static unsigned sector_pos(unsigned cl, unsigned s){ return (DATA_SECTOR + (cl - 2) * CLUSTER_SECS + s) * 512U; }

static void write_sector(unsigned cl, unsigned s, const unsigned char *d)
{
 unsigned i, p = sector_pos(cl, s);
 for (i = 0; i < 512; ++i) cu_vfat_write(p + i, d[i]);
}

static void read_sector(unsigned cl, unsigned s, unsigned char *d)
{
 unsigned i, p = sector_pos(cl, s);
 for (i = 0; i < 512; ++i) d[i] = (unsigned char)cu_vfat_read(p + i);
}

/* Bytes [0, len) of a file whose chain starts at cl, as the guest reads them. */
static void read_chain(unsigned cl, unsigned char *d, unsigned len)
{
 unsigned off = 0;
 unsigned char sec[512];
 while (off < len){
  unsigned s = (off / 512U) % CLUSTER_SECS;
  unsigned n = (len - off < 512U) ? (len - off) : 512U;
  if ((off != 0) && (s == 0)) cl = fat_get(cl);
  read_sector(cl, s, sec);
  memcpy(d + off, sec, n);
  off += n;
 }
}

static void fill(unsigned char *d, unsigned len, unsigned seed)
{
 unsigned i;
 for (i = 0; i < len; ++i) d[i] = (unsigned char)((i * 7U + seed * 13U + (i >> 9)) & 0xFF);
}

int main(void)
{
 char templ[] = "/tmp/cuzebox-sdrefused-XXXXXX";
 char *dir = mkdtemp(templ);
 char setpath[1024], path[1024];
 static unsigned char old[20043], want[40000], got[40000], host[20043];
 unsigned id, cl, cl2, s, len;

 assert(dir != NULL);
 snprintf(setpath, sizeof(setpath), "%s/", dir);
 filesys_setpath(setpath, NULL, 0);
 filesys_set_sd_allow_new_files(FALSE);
 cu_vfat_set_notice_hook(on_notice);
 fill(old, sizeof(old), 1);
 snprintf(path, sizeof(path), "%s/telnet.bas", dir);
 must_write_file(path, old, sizeof(old));
 cu_vfat_reset();

 /* 1. A new file, as FatFs saves one: the entry first (no clusters), data,
 **    then the entry linked to its chain with the final size. Some sectors
 **    are written before the link, some after. */
 len = 20804U;
 fill(want, len, 2);
 id = free_slot();
 set_entry(id, "TELNETC BAS", 0, 0); commit(id);
 cl = alloc_cluster();
 for (s = 0; s < 20; ++s) write_sector(cl, s, want + s * 512U);
 set_entry(id, "TELNETC BAS", cl, len); commit(id);
 for (s = 20; s < (len + 511U) / 512U; ++s) write_sector(cl, s, want + s * 512U);
 set_entry(id, "TELNETC BAS", cl, len); commit(id);
 read_chain(entry_start(id), got, len);
 assert(memcmp(got, want, len) == 0);       /* the program reads back its save */
 snprintf(path, sizeof(path), "%s/telnetc.bas", dir);
 assert(fsize(path) < 0);                    /* the host folder is not changed */
 assert(noticed("telnetc.bas"));             /* and the user is told */
 printf("  new file kept in memory, host unchanged, notice: %s\n", notices[0]);

 /* 2. An existing file grows past its host size into a second cluster. Its
 **    host copy keeps its size; the program reads the whole new content. */
 id = find_slot("telnet.bas");
 cl = entry_start(id);
 len = 33000U;
 fill(want, len, 3);
 cl2 = alloc_cluster();
 fat_set(cl, cl2);
 for (s = 0; s < (len + 511U) / 512U; ++s) write_sector((s < CLUSTER_SECS) ? cl : cl2, s % CLUSTER_SECS, want + s * 512U);
 entry(id)[28] = len & 0xFF; entry(id)[29] = (len >> 8) & 0xFF; entry(id)[30] = len >> 16; entry(id)[31] = 0;
 commit(id);
 read_chain(cl, got, len);
 assert(memcmp(got, want, len) == 0);
 snprintf(path, sizeof(path), "%s/telnet.bas", dir);
 assert(fsize(path) == (long long)sizeof(old));
 read_file(path, host, sizeof(host));
 assert(memcmp(host, want, sizeof(host)) == 0);  /* rewriting its current extent is allowed */
 assert(noticed("telnet.bas"));
 printf("  growth kept in memory past the host size\n");

 /* 3. A new name linked to the existing file's clusters (seen as a rename):
 **    the host file is not renamed, and the old data stays readable under the
 **    new name. */
 id = free_slot();
 set_entry(id, "COPY    BAS", cl, sizeof(old)); commit(id);
 snprintf(path, sizeof(path), "%s/copy.bas", dir);
 assert(fsize(path) < 0);
 read_chain(cl, got, sizeof(old));
 assert(memcmp(got, want, sizeof(old)) == 0);
 snprintf(path, sizeof(path), "%s/telnet.bas", dir);
 assert(fsize(path) == (long long)sizeof(old));
 assert(noticed("copy.bas"));
 printf("  rename refused on the host, data still readable\n");

 /* 4. The player then allows new files: what was held in memory reaches the
 **    host. The new file is created with its content, the grown file gets its
 **    full new content, and the name sharing telnet.bas does not shrink it. */
 assert(cu_vfat_commit_refused() == 0U);   /* nothing while still refused */
 filesys_set_sd_allow_new_files(TRUE);
 assert(cu_vfat_commit_refused() == 2U);
 snprintf(path, sizeof(path), "%s/telnetc.bas", dir);
 assert(fsize(path) == 20804);
 fill(want, 20804U, 2);
 read_file(path, got, 20804U);
 assert(memcmp(got, want, 20804U) == 0);
 snprintf(path, sizeof(path), "%s/telnet.bas", dir);
 assert(fsize(path) == 33000);
 fill(want, 33000U, 3);
 read_file(path, got, 33000U);
 assert(memcmp(got, want, 33000U) == 0);
 snprintf(path, sizeof(path), "%s/copy.bas", dir);
 assert(fsize(path) < 0);
 assert(cu_vfat_commit_refused() == 0U);   /* all saved: nothing left */
 printf("  allowed afterwards: held files saved to the host\n");

 filesys_flushall();
 printf("refused_regression: PASS\n");
 return 0;
}

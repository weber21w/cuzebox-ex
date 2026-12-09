/* Netplay players with different folders must get byte-identical SD cards. */
#include "filesys.h"
#include "cu_vfat.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define CARD_BYTES (CU_VFAT_SYS_SIZE + 24U * 0x8000U)

static void put(const char *dir, const char *name, const char *text)
{
 char p[1024]; FILE *f;
 snprintf(p, sizeof(p), "%s/%s", dir, name);
 f = fopen(p, "wb"); assert(f); fputs(text, f); fclose(f);
}
static void sub(const char *dir, const char *name)
{
 char p[1024]; snprintf(p, sizeof(p), "%s/%s", dir, name); assert(mkdir(p, 0755) == 0);
}
static void use(const char *dir, const char *game)
{
 char p[1024], leaf[256];
 snprintf(p, sizeof(p), "%s/%s", dir, game); filesys_setpath(p, leaf, sizeof(leaf));
}
static unsigned char *card(void)
{
 unsigned char *b = malloc(CARD_BYTES); unsigned i;
 assert(b); for (i = 0; i < CARD_BYTES; i++) b[i] = (unsigned char)cu_vfat_read(i);
 return b;
}
static int listed(const char *name)
{
 cu_state_vfat_t *vs = cu_vfat_get_state(); int i;
 for (i = 0; i < (int)CU_VFAT_ROOT_SIZE; i++) if (strcmp(vs->hnames[i], name) == 0) return 1;
 return 0;
}

int main(void)
{
 char a[] = "/tmp/cuzebox-share-a-XXXXXX", b[] = "/tmp/cuzebox-share-b-XXXXXX", cmd[256], name[64];
 static uint8 ids[CU_VFAT_SHARE_MAX * CU_VFAT_SHARE_ID], bits[CU_VFAT_SHARE_MAX / 8U], fat[11];
 unsigned char *host, *guest, *plain;
 auint count;
 assert(mkdtemp(a) && mkdtemp(b));
 /* Same files, made in another order, plus differences */
 put(a, "MyGame.uze", "the game"); put(a, "music.dat", "music"); put(a, "ART.DAT", "art"); put(a, "level.dat", "version 1");
 put(a, "eeprom.bin", "host save"); put(a, "hostonly.dat", "x"); put(a, "other.uze", "other");
 sub(a, "maps"); put(a, "maps/two.map", "2"); put(a, "maps/one.map", "1"); sub(a, "hostdir"); put(a, "hostdir/h.txt", "h");
 sub(b, "maps"); put(b, "maps/one.map", "1"); put(b, "maps/extra.map", "e"); put(b, "maps/two.map", "2");
 put(b, "zzz.dat", "z"); put(b, "level.dat", "version 2"); put(b, "art.dat", "art"); put(b, "music.dat", "music");
 put(b, "eeprom.bin", "guest"); put(b, "game renamed.uze", "the game");

 use(a, "MyGame.uze"); count = cu_vfat_share_scan(ids); cu_vfat_tofat(filesys_getleaf(), fat);
 use(b, "game renamed.uze"); cu_vfat_reset(); plain = card(); assert(listed("zzz.dat"));
 cu_vfat_share_match(ids, count, bits); cu_vfat_share_set(TRUE, fat); cu_vfat_reset(); guest = card();
 assert(listed("game renamed.uze") && listed("art.dat") && listed("music.dat") && listed("maps"));
 assert(!listed("zzz.dat") && !listed("level.dat") && !listed("eeprom.bin"));
 assert(cu_vfat_share_hidden(name, sizeof(name)) == 3U); /* level.dat, zzz.dat, maps/extra.map */
 assert(memcmp(&guest[0x040200U], "MYGAME  UZE", 11) == 0);

 use(a, "MyGame.uze"); assert(cu_vfat_share_scan(ids) == count);
 cu_vfat_share_accept(bits); cu_vfat_share_set(TRUE, fat); cu_vfat_reset(); host = card();
 assert(listed("MyGame.uze") && !listed("hostonly.dat") && !listed("hostdir") && !listed("other.uze"));
 assert(cu_vfat_share_hidden(name, sizeof(name)) == 3U); /* hostonly.dat, level.dat, hostdir/h.txt */
 assert(memcmp(host, guest, CARD_BYTES) == 0);
 assert(memcmp(host, plain, CARD_BYTES) != 0);

 /* After the match the whole folder is back. */
 cu_vfat_share_set(FALSE, NULL); cu_vfat_reset(); assert(listed("hostonly.dat") && listed("eeprom.bin"));
 free(host); free(guest); free(plain); filesys_flushall();
 snprintf(cmd, sizeof(cmd), "rm -rf %s %s", a, b); assert(system(cmd) == 0);
 puts("shared netplay SD card regression: PASS");
 return 0;
}

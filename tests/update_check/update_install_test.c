/* make -f tests/preferences/Makefile update-install-test: reading a release's
** SHA256SUMS, the package names, and which files an update keeps. */
#define UPDATE_CHECK_NO_THREAD
#include "../../update_install.c"

#include <stdio.h>

static int failures;

#define CHECK(cond) do{ if (!(cond)){ printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } }while(0)

int main(void)
{
	char h[65];
	static char const sums[] =
		"20694bedf8069f3e4ab48906d980ae1b12888263656a4dc510cd8d3efb4015f3  CUEX-linux-x86_64.tar.gz\n"
		"686584A3406998C1BB0EC3033C7654CEFAAA49881AB5CFAFD7B17B1E1FFD41B8  CUEX-linux-x86_64.AppImage\r\n"
		"bf2a7f614005dd6ec2b2b69a63be872dc048a4fe337f7d97c3f5ae691cbe7764 *CUEX-windows-x86_64.zip\n"
		"74f2287259  CUEX-short.zip\n"
		"0aa2b1de2a5698b20a23e93d539a9a8e82ca0117496c5bdf05d198805f42bb3b  FFmpeg-9.0.2-source.tar.gz";

	CHECK(update_sums_find(sums, "CUEX-linux-x86_64.AppImage", h));
	CHECK(strcmp(h, "686584a3406998c1bb0ec3033c7654cefaaa49881ab5cfafd7b17b1e1ffd41b8") == 0);	/* lower case, no \r */
	CHECK(update_sums_find(sums, "CUEX-windows-x86_64.zip", h));	/* sha256sum's "*" */
	CHECK(strcmp(h, "bf2a7f614005dd6ec2b2b69a63be872dc048a4fe337f7d97c3f5ae691cbe7764") == 0);
	CHECK(update_sums_find(sums, "FFmpeg-9.0.2-source.tar.gz", h));	/* last line, no newline */
	CHECK(!update_sums_find(sums, "CUEX-linux-x86_64.App", h) && (h[0] == 0));	/* whole names only */
	CHECK(!update_sums_find(sums, "CUEX-short.zip", h));	/* not a SHA-256 */
	CHECK(!update_sums_find(sums, "CUEX-linux-aarch64.AppImage", h));
	CHECK(!update_sums_find(NULL, "x", h));
	CHECK(!update_sums_find(sums, "", h));

	/* A Windows update keeps the player's settings and themes. */
	CHECK(update_install_keep_existing("config.cfg"));
	CHECK(update_install_keep_existing("CONFIG.CFG"));
	CHECK(update_install_keep_existing("themes/dark.cfg"));
	CHECK(!update_install_keep_existing("config.default.cfg"));
	CHECK(!update_install_keep_existing("cuzebox.exe"));
	CHECK(!update_install_keep_existing("roms/Bootloader.hex"));

	/* The package names: an AppImage only when run as one. */
#if defined(__linux__) && (defined(__x86_64__) || defined(__aarch64__))
	unsetenv("APPIMAGE");
	CHECK(update_install_asset() == NULL);
	CHECK(update_install_sums() == NULL);
	setenv("APPIMAGE", "/tmp/CUEX.AppImage", 1);
#if defined(__x86_64__)
	CHECK(strcmp(update_install_asset(), "CUEX-linux-x86_64.AppImage") == 0);
	CHECK(strcmp(update_install_sums(), "CUEX-linux-x86_64-SHA256SUMS.txt") == 0);
#else
	CHECK(strcmp(update_install_asset(), "CUEX-linux-aarch64.AppImage") == 0);
	CHECK(strcmp(update_install_sums(), "CUEX-linux-aarch64-SHA256SUMS.txt") == 0);
#endif
#endif

	if (failures != 0){
		printf("update_install: %d FAILED\n", failures);
		return 1;
	}
	printf("update_install: PASS\n");
	return 0;
}

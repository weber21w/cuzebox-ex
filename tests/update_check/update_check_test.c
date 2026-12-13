/* make -f tests/preferences/Makefile update-check-test: release names and the
** GitHub reply the update check reads, with no network. */
#define UPDATE_CHECK_NO_THREAD
#include "../../update_check.c"

#include <stdio.h>

static int failures;

#define CHECK(cond) do{ if (!(cond)){ printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } }while(0)

int main(void)
{
	char tag[32];

	CHECK(update_is_release_name("v2026.12.12"));
	CHECK(update_is_release_name("v2026.12.09.3"));
	CHECK(update_is_release_name("v1"));
	CHECK(!update_is_release_name("v2026.12.12-3-gabc1234"));	/* a development build */
	CHECK(!update_is_release_name("v2026.12.12-dirty"));
	CHECK(!update_is_release_name("2026.12.12"));
	CHECK(!update_is_release_name("v2026..12"));
	CHECK(!update_is_release_name("v2026.12."));
	CHECK(!update_is_release_name("v"));
	CHECK(!update_is_release_name("unknown"));
	CHECK(!update_is_release_name(""));
	CHECK(!update_is_release_name(NULL));

	CHECK(update_compare_releases("v2026.12.12", "v2026.12.12") == 0);
	CHECK(update_compare_releases("v2026.12.13", "v2026.12.12") > 0);
	CHECK(update_compare_releases("v2026.12.09.3", "v2026.12.09") > 0);	/* a second release that day */
	CHECK(update_compare_releases("v2026.12.09", "v2026.12.09.3") < 0);
	CHECK(update_compare_releases("v2026.12.10", "v2026.12.09.3") > 0);
	CHECK(update_compare_releases("v2027.1.1", "v2026.12.31") > 0);
	CHECK(update_compare_releases("v2026.2.1", "v2026.10.1") < 0);		/* numbers, not text */

	CHECK(remote_release_tag_from_json("{\"url\":\"x\",\"tag_name\":\"v2026.12.12\",\"name\":\"y\"}", tag, sizeof(tag)));
	CHECK(strcmp(tag, "v2026.12.12") == 0);
	CHECK(remote_release_tag_from_json("{\n  \"tag_name\" : \"v2026.12.13\",\n}", tag, sizeof(tag)));
	CHECK(strcmp(tag, "v2026.12.13") == 0);
	CHECK(!remote_release_tag_from_json("{\"message\":\"Not Found\"}", tag, sizeof(tag)) && (tag[0] == 0));
	CHECK(!remote_release_tag_from_json("{\"tag_name\":\"v1 \\\"evil\"}", tag, sizeof(tag)) && (tag[0] == 0));
	CHECK(!remote_release_tag_from_json("{\"tag_name\":\"\"}", tag, sizeof(tag)));
	CHECK(!remote_release_tag_from_json("{\"tag_name\":\"v2026.12.12", tag, sizeof(tag)) && (tag[0] == 0));	/* cut off */
	CHECK(!remote_release_tag_from_json("{\"tag_name\":\"v2026.12.12.1234567890.1234567890.1234567890\"}", tag, 16U) && (tag[0] == 0));
	CHECK(!remote_release_tag_from_json(NULL, tag, sizeof(tag)));

	if (failures != 0){
		printf("update check: %d FAILED\n", failures);
		return 1;
	}
	printf("update check: PASS\n");
	return 0;
}

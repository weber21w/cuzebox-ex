/* Hardware-measured ESP8266 network timing on emulated time:
 *   reset auto-connect: WIFI CONNECTED at 2.5 s, WIFI GOT IP at 4.0 s
 *   TLS hold: 3.4 s with a client certificate, 1.0 s without one or when the
 *   saved UzeNet link resumes its session; dropped after a handshake error
 *   UzeNet TLS name/auth scope ends when link 0 leaves transparent mode
 *   CUZEBOX_ESP_FAST_NET=1 restores the fast legacy timings
 * Run with argument "fast" under CUZEBOX_ESP_FAST_NET=1 for the fast checks. */
#include "cu_esp_net.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static cu_state_esp_t test_state;
cu_state_esp_t* cu_esp_get_state(void){ return &test_state; }
auint cu_esp_get_time_seconds(void){ return 1u; }
void cu_message(char const* fmt,...){(void)fmt;}
void cu_error(char const* fmt,...){(void)fmt;}
void cu_unf(char const* s){(void)s;}
static char out[4096];
static size_t out_n;
void cu_esp_txp(const char *s){ size_t n=strlen(s); if(out_n+n<sizeof(out)){memcpy(out+out_n,s,n);out_n+=n;out[out_n]=0;} }
void cu_esp_txl(const char *s,auint n){(void)s;(void)n;}
void cu_esp_txi(sint32 v){(void)v;}
void cu_esp_txp_ok(void){ cu_esp_txp("OK\r\n"); }

#define CHECK(x,m) do{ if(!(x)){ fprintf(stderr,"FAIL: %s (line %d) out=[%s]\n",m,__LINE__,out); return 1; } }while(0)

/* Run the association timers in 1 ms emulated steps; return the time (ms)
 * at which each message appeared, or 0 if it did not within limit_ms. */
static void run_wifi(unsigned limit_ms, unsigned *connected_ms, unsigned *gotip_ms)
{
	*connected_ms = *gotip_ms = 0u;
	for(unsigned t = 1u; t <= limit_ms; t++){
		cu_esp_ap_join_tick(&test_state, ESP_AT_MS_DELAY);
		if(!*connected_ms && strstr(out, "WIFI CONNECTED\r\n")) *connected_ms = t;
		if(!*gotip_ms && strstr(out, "WIFI GOT IP\r\n")) *gotip_ms = t;
	}
}

static void boot(void)
{
	memset(&test_state, 0, sizeof(test_state));
	test_state.emulation_model = 1u;
	out_n = 0u; out[0] = 0;
	cu_esp_reset_network();
}

static int test_fast(void)
{
	unsigned c, g;
	boot();
	run_wifi(1000u, &c, &g);
	CHECK(g >= 100u && g <= 600u, "fast: GOT IP 0.1..0.6 s after boot");
	CHECK(c && c < g, "fast: WIFI CONNECTED precedes GOT IP");
#if defined(ENABLE_OPENSSL)
	test_state.ssl_auth_mode[1] = 3u;
	CHECK(cu_esp_tls_hold_ms(1u) == 0u, "fast: no TLS hold");
#endif
	CHECK(cu_esp_connect_hold_ms(ESP_PROTO_TCP) >= 50u && cu_esp_connect_hold_ms(ESP_PROTO_TCP) < 250u, "fast: legacy TCP jitter");
	puts("esp_net_timing_regression (fast): PASS");
	return 0;
}

int main(int argc, char **argv)
{
	unsigned c, g;
	if(argc > 1 && !strcmp(argv[1], "fast"))
		return test_fast();
	unsetenv("CUZEBOX_ESP_WIFI_CONNECT_MS");
	unsetenv("CUZEBOX_ESP_WIFI_GOTIP_MS");
	CHECK(!cu_esp_fast_net(), "CUZEBOX_ESP_FAST_NET must be unset for the default checks");

	/* Saved credentials: CONNECTED then GOT IP, inside the measured ranges. */
	boot();
	run_wifi(10000u, &c, &g);
	CHECK(c == 2500u, "WIFI CONNECTED 2.5 s after boot");
	CHECK(g == 4000u, "WIFI GOT IP 1.5 s after association");
	CHECK(strstr(out, "WIFI CONNECTED\r\nWIFI GOT IP\r\n") != NULL, "association then address");
	CHECK((test_state.state & ESP_AP_CONNECTED) != 0u, "station connected after GOT IP");

	/* The station is not connected before its address arrives. */
	boot();
	run_wifi(3999u, &c, &g);
	CHECK(c == 2500u && g == 0u && !(test_state.state & ESP_AP_CONNECTED), "no IP before 4.0 s");

	/* Auto-connect off: the AT layer clears ip_delay_timer; nothing prints. */
	boot();
	test_state.ip_delay_timer = 0u;
	run_wifi(10000u, &c, &g);
	CHECK(c == 0u && g == 0u && out_n == 0u, "cancelled auto-connect stays silent");

	/* Environment overrides. */
	setenv("CUZEBOX_ESP_WIFI_CONNECT_MS", "1000", 1);
	setenv("CUZEBOX_ESP_WIFI_GOTIP_MS", "13500", 1);
	boot();
	run_wifi(20000u, &c, &g);
	CHECK(c == 1000u && g == 14500u, "Wi-Fi timing overrides");
	unsetenv("CUZEBOX_ESP_WIFI_CONNECT_MS");
	unsetenv("CUZEBOX_ESP_WIFI_GOTIP_MS");

	/* Connect hold: 40 ms TCP. */
	CHECK(cu_esp_connect_hold_ms(ESP_PROTO_TCP) == 40u && cu_esp_connect_hold_ms(ESP_PROTO_SSL|ESP_PROTO_TCP) == 40u, "TCP connect 40 ms");

	/* Emulated clock follows the AVR cycle counter across a 32-bit wrap. */
	{
		uint32 t0;
		test_state.last_cycle_tick = 0xFFFFFFFFu - ESP_AT_MS_DELAY * 5u;
		t0 = cu_esp_emu_ms();
		test_state.last_cycle_tick = WRAP32(test_state.last_cycle_tick + ESP_AT_MS_DELAY * 20u);
		CHECK(cu_esp_emu_ms() - t0 == 20u, "emulated clock survives cycle wrap");
		test_state.last_cycle_tick -= ESP_AT_MS_DELAY * 100u;
		CHECK(cu_esp_emu_ms() - t0 == 20u, "backwards cycle step does not move the clock");
	}

#if defined(ENABLE_OPENSSL)
	boot();
	/* Stock user TLS. */
	test_state.ssl_auth_mode[1] = 0u;
	CHECK(cu_esp_tls_hold_ms(1u) == 1000u, "TLS without client certificate 1.0 s");
	test_state.ssl_auth_mode[1] = 3u;
	CHECK(cu_esp_tls_hold_ms(1u) == 3400u, "TLS with client certificate 3.4 s");
	/* Saved UzeNet link: full handshake, then resumed, then dropped on error. */
	test_state.uzenet_link_enabled = 1u; test_state.uzenet_link_active = 1u;
	test_state.uzenet_link_auth = 3u; test_state.uzenet_link_port = 443u;
	strcpy((char *)test_state.uzenet_link_host, "uzenet.example");
	test_state.translink_boot_pending = 2u;
	CHECK(cu_esp_tls_hold_ms(0u) == 3400u, "first saved-link handshake is full");
	cu_tls_hold_begin(0u, 100u);
	CHECK(test_state.link_ready_ms[0] == 3500u, "TLS deadline counts from TLS start");
	cu_tls_hold_note_result(0u, 1u);
	CHECK(cu_esp_tls_hold_ms(0u) == 1000u, "saved link resumes its session");
	CHECK(cu_esp_tls_hold_ms(1u) == 3400u, "resumption never applies to user links");
	cu_esp_reset_network();
	test_state.uzenet_link_active = 1u; test_state.translink_boot_pending = 2u;
	CHECK(cu_esp_tls_hold_ms(0u) == 1000u, "session ticket survives an ESP reset (NVS)");
	cu_tls_hold_begin(0u, 0u);
	cu_tls_hold_note_result(0u, 0u);
	CHECK(cu_esp_tls_hold_ms(0u) == 3400u, "handshake error drops the ticket");
	cu_tls_hold_begin(0u, 0u); cu_tls_hold_note_result(0u, 1u);
	strcpy((char *)test_state.uzenet_link_host, "other.example");
	CHECK(cu_esp_tls_hold_ms(0u) == 3400u, "changed saved link does not resume");
	strcpy((char *)test_state.uzenet_link_host, "uzenet.example");
	cu_tls_hold_begin(0u, 0u); cu_tls_hold_note_result(0u, 1u);
	setenv("CUZEBOX_ESP_TLS_RESUME_MS", "250", 1);
	CHECK(cu_esp_tls_hold_ms(0u) == 250u, "TLS resume override");
	unsetenv("CUZEBOX_ESP_TLS_RESUME_MS");
#endif

	/* UzeNet TLS name/auth scope (un_saved_link.inc un_link_service). */
	test_state.uzenet_link_enabled = 1u; test_state.uzenet_link_active = 1u;
	test_state.translink_boot_pending = 2u; test_state.user_input_mode = ESP_USER_MODE_AT;
	cu_esp_uzenet_link_scope_tick();
	CHECK(test_state.uzenet_link_active, "scope kept while the saved link is starting");
	test_state.translink_boot_pending = 0u; test_state.user_input_mode = ESP_USER_MODE_UNVARNISHED;
	cu_esp_uzenet_link_scope_tick();
	CHECK(test_state.uzenet_link_active, "scope kept in transparent mode");
	test_state.user_input_mode = ESP_USER_MODE_AT;	/* +++ */
	cu_esp_uzenet_link_scope_tick();
	CHECK(!test_state.uzenet_link_active, "leaving transparent mode ends the UzeNet TLS scope");
	test_state.uzenet_link_active = 1u; test_state.user_input_mode = ESP_USER_MODE_UNVARNISHED;
	test_state.uzenet_link_enabled = 0u;	/* AT+UNLINKDEL */
	cu_esp_uzenet_link_scope_tick();
	CHECK(!test_state.uzenet_link_active, "deleting the saved link ends the scope");
#if defined(ENABLE_OPENSSL)
	test_state.uzenet_link_enabled = 1u; test_state.uzenet_link_active = 1u; test_state.translink_boot_pending = 2u;
	CHECK(cu_esp_tls_hold_ms(0u) == 3400u, "deleting the saved link drops its ticket");
#endif

	puts("esp_net_timing_regression: PASS (Wi-Fi 2.5/4.0 s, TCP 40 ms, TLS 3.4/1.0 s, UzeNet TLS scope)");
	return 0;
}

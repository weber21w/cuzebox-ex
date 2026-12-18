/*
 *  ESP8266 peripheral AT/System
 *
 *  Copyright (C) 2016
 *    Sandor Zsuga (Jubatian)
 *  Uzem (the base of CUzeBox) is copyright (C)
 *    David Etherton,
 *    Eric Anderton,
 *    Alec Bourque (Uze),
 *    Filipe Rinaldi,
 *    Sandor Zsuga (Jubatian),
 *    Matt Pandina (Artcfox)
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 3 of the License, or
 *  (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#include "cu_esp.h"
#include "cu_uart.h"
#include "midi.h"
#include "cu_types.h"

#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	#ifndef WIN32_LEAN_AND_MEAN
		#define WIN32_LEAN_AND_MEAN
	#endif
	#include <winsock2.h>
	#include <ws2tcpip.h>
	#include <windows.h>
#else /* POSIX system (Linux, OSX, etc) */
	#include <sys/socket.h>
	#include <netinet/in.h>
	#include <sys/ioctl.h>
	#include <netinet/tcp.h>
	#include <arpa/inet.h>
	#include <netdb.h>
	#include <unistd.h>
	#include <errno.h>
	#include <termios.h>
	#include <fcntl.h>
	#include <sys/time.h>
#endif

void cu_esp_apply_serial_route_live(void);

#ifdef __EMSCRIPTEN__
	#include <emscripten.h>
	#include <emscripten/websocket.h>
	#include <emscripten/threading.h>
	#include <emscripten/posix_socket.h>
	static EMSCRIPTEN_WEBSOCKET_T bridgeSocket = 0;
#endif

#if !defined(ENABLE_ESP)

static cu_state_esp_t esp_state;

cu_state_esp_t* cu_esp_get_state(void){ return &esp_state; }

void cu_esp_reset(auint cycle){ (void)cycle; memset(&esp_state, 0, sizeof(esp_state)); }
void cu_esp_send(auint data, auint cycle){ (void)data; (void)cycle; }
auint cu_esp_recv(auint cycle){ (void)cycle; return 0xFFu; }
void cu_esp_clear_at_command(void){}
void cu_esp_reset_pin(uint8 state, auint cycle){ (void)state; (void)cycle; }

void cu_esp_reset_network(void){}
auint cu_esp_verify_mac_string(auint pos){ (void)pos; return 0u; }
void cu_esp_external_write(uint8 val){ (void)val; }
void cu_esp_external_read(void){}
auint cu_esp_net_last_error(void){ return 0u; }
sint32 cu_esp_net_connect(sint8 *hostname, uint32 sock, uint32 port, uint32 type){ (void)hostname; (void)sock; (void)port; (void)type; return ESP_SOCKET_ERROR; }
sint32 cu_esp_net_connect_ex(sint8 *hostname, uint32 sock, uint32 port, uint32 type, uint32 local_port, uint32 udp_mode){ (void)hostname; (void)sock; (void)port; (void)type; (void)local_port; (void)udp_mode; return ESP_SOCKET_ERROR; }
sint32 cu_esp_net_send(uint32 sock, sint8 *buf, sint32 len, sint32 flags){ (void)sock; (void)buf; (void)len; (void)flags; return ESP_SOCKET_ERROR; }
sint32 cu_esp_listen(uint32 port){ (void)port; return ESP_SOCKET_ERROR; }
uint8 cu_esp_ssl_link_busy(uint32 except_sock){ (void)except_sock; return 0u; }
sint32 cu_esp_net_recv(uint32 sock, sint8 *buf, sint32 len, sint32 flags){ (void)sock; (void)buf; (void)len; (void)flags; return ESP_SOCKET_ERROR; }
void cu_esp_net_send_unvarnished(sint8 *buf, auint len){ (void)buf; (void)len; }
auint cu_esp_atoi(char *str){ return (auint)atoi(str ? str : "0"); }
sint32 cu_esp_get_last_error(void){ return 0; }
sint32 cu_esp_init_sockets(void){ return 0; }
void cu_esp_net_cleanup(void){}
void cu_esp_close_socket(uint32 sock){ (void)sock; }

void cu_esp_update(void){}
void cu_esp_txi(sint32 i){ (void)i; }
void cu_esp_txp(const char *s){ (void)s; }
void cu_esp_txl(const char *s, auint len){ (void)s; (void)len; }
void cu_esp_txp_ok(void){}
void cu_esp_txp_error(void){}
void cu_esp_at_txp_bad_command(void){}
void cu_esp_timed_stall(auint cycles){ (void)cycles; }
auint cu_esp_update_timer_counts(auint cycle){ return cycle; }
sint32 cu_esp_process_ipd(void){ return 0; }
void cu_esp_save_config(void){}
auint cu_esp_load_config(void){ return 0u; }
auint cu_esp_reload_config_runtime(void){ return 0u; }
void cu_esp_runtime_shutdown(void){}
boole cu_esp_config_live_ready(void){ return FALSE; }
boole cu_esp_append_live_config(FILE *f, boole with_comments){ (void)f; (void)with_comments; return FALSE; }
boole cu_esp_append_default_config(FILE *f, boole with_comments){ (void)f; (void)with_comments; return FALSE; }
boole cu_esp_append_config_from_path(FILE *f, const char *path, boole with_comments){ (void)f; (void)path; (void)with_comments; return FALSE; }
void cu_esp_process_at(sint8 *cmd_buf){ (void)cmd_buf; }

void cu_esp_reset_factory(void){}
void cu_esp_save_translink(void){}
void cu_esp_save_uart(void){}
void cu_esp_save_station_mac(void){}
void cu_esp_save_station_ip(void){}
void cu_esp_save_soft_ap_mac(void){}
void cu_esp_save_soft_ap_ip(void){}
void cu_esp_save_soft_ap_credentials(void){}
void cu_esp_save_dhcp(void){}
void cu_esp_save_mode(void){}
void cu_esp_save_wifi_credentials(void){}
void cu_esp_save_auto_conn(void){}

sint16 ping_icmp_raw(const char *host, sint16 timeout_ms){ (void)host; (void)timeout_ms; return -1; }
sint16 ping_udp(const char *host, sint16 timeout_ms){ (void)host; (void)timeout_ms; return -1; }
sint16 ping_tcp(const char *host, sint16 timeout_ms){ (void)host; (void)timeout_ms; return -1; }
uint16 cu_esp_checksum_oc(void *b, sint32 len){ (void)b; (void)len; return 0u; }

sint32 cu_esp_host_serial_start(void){ return ESP_SERIAL_OPEN_ERROR; }
void cu_esp_host_serial_end(void){}
void cu_esp_host_serial_write(uint8 c){ (void)c; }
uint8 cu_esp_host_serial_read(void){ return 0u; }
auint cu_esp_host_serial_rx_bytes_ready(void){ return 0u; }
sint32 cu_esp_tcp_serial_start(void){ return ESP_SERIAL_OPEN_ERROR; }
void cu_esp_tcp_serial_end(void){}
void cu_esp_tcp_serial_write(uint8 c){ (void)c; }
uint8 cu_esp_tcp_serial_read(void){ return 0u; }
auint cu_esp_tcp_serial_rx_bytes_ready(void){ return 0u; }
auint cu_esp_get_tcp_serial_state(void){ return CU_ESP_TCP_SERIAL_STATE_DISCONNECTED; }
sint32 cu_esp_get_tcp_serial_last_error(void){ return 0; }
char const* cu_esp_get_tcp_serial_host(void){ return ""; }
void cu_esp_set_tcp_serial_host(char const* host){ (void)host; }
auint cu_esp_get_tcp_serial_port(void){ return 0u; }
void cu_esp_set_tcp_serial_port(auint port){ (void)port; }
boole cu_esp_get_tcp_serial_auto_reconnect(void){ return FALSE; }
void cu_esp_set_tcp_serial_auto_reconnect(boole enable){ (void)enable; }
auint cu_esp_get_serial_route(void){ return CU_ESP_SERIAL_DISCONNECTED; }
void cu_esp_set_serial_route(auint route){ (void)route; }
auint cu_esp_get_serial_esp_model(void){ return 3u; }
void cu_esp_set_serial_esp_model(auint model){ (void)model; }
boole cu_esp_get_softap_enabled(void){ return TRUE; }
void cu_esp_set_softap_enabled(boole enable){ (void)enable; }
char const* cu_esp_get_host_serial_device_name(void){ return ""; }
void cu_esp_set_host_serial_device_name(char const* name){ (void)name; }
char const* cu_esp_get_host_midi_port_name(void){ return ""; }
void cu_esp_set_host_midi_port_name(char const* name){ (void)name; }
auint cu_esp_get_virtual_midi_mode(void){ return CU_ESP_VIRTUAL_MIDI_BIDIRECTIONAL; }
void cu_esp_set_virtual_midi_mode(auint mode){ (void)mode; }
char const* cu_esp_get_virtual_midi_port_name(void){ return ""; }
void cu_esp_set_virtual_midi_port_name(char const* name){ (void)name; }
auint cu_esp_get_uart_profile(void){ return CU_UART_PROFILE_FAST; }
void cu_esp_set_uart_profile(auint profile){ (void)profile; }
auint cu_esp_get_time_seconds(void){ return (auint)time(NULL); }

void cu_esp_at(void){}
void cu_esp_at_bad_command(void){}
void cu_esp_at_debug(sint8 *cmd_buf){ (void)cmd_buf; }
void cu_esp_at_sysmsg(sint8 *cmd_buf){ (void)cmd_buf; }
void cu_esp_at_sysadc(sint8 *cmd_buf){ (void)cmd_buf; }
void cu_esp_at_sysram(sint8 *cmd_buf){ (void)cmd_buf; }
void cu_esp_at_sysgpiowrite(sint8 *cmd_buf){ (void)cmd_buf; }
void cu_esp_at_sysgpioread(sint8 *cmd_buf){ (void)cmd_buf; }
void cu_esp_at_sysiogetcfg(sint8 *cmd_buf){ (void)cmd_buf; }
void cu_esp_at_sysiosetcfg(sint8 *cmd_buf){ (void)cmd_buf; }

uint32 cu_esp_now_ms(void){ return 0u; }
void cu_esp_net_tick(void){}
auint cu_esp_net_link_state(uint32 sock){ (void)sock; return CU_ESP_LS_IDLE; }
auint cu_esp_net_link_take_connected(uint32 sock){ (void)sock; return 0u; }
auint cu_esp_net_link_take_error(uint32 sock, sint32 *err_out){ (void)sock; if(err_out) *err_out = 0; return 0u; }
sint32 cu_esp_ping_async_start(const char *host, sint16 timeout_ms){ (void)host; (void)timeout_ms; return -1; }
sint32 cu_esp_ping_async_poll(sint16 *rtt_ms){ if(rtt_ms) *rtt_ms = -1; return -1; }
sint32 cu_esp_dns_async_start(const char *host){ (void)host; return -1; }
sint32 cu_esp_dns_async_poll(uint32 *ipv4_be){ if(ipv4_be) *ipv4_be = 0u; return -1; }
sint32 cu_esp_udp_send_resolve_async_start(uint32 sock, const char *host, uint16 port){ (void)sock; (void)host; (void)port; return -1; }

#else

#ifndef CU_ARRLEN
	#define CU_ARRLEN(a)	(sizeof(a) / sizeof((a)[0]))
#endif

#ifndef ESP_CIPBUF_MAX_LINKS
	#define ESP_CIPBUF_MAX_LINKS	ESP_MAX_LINKS
#endif

/* ------------------------------------------------------------------------- */
/* Escape guard time (real ESP uses ~1s before and after "+++")               */
/* ------------------------------------------------------------------------- */
#define CU_ESP_ESCAPE_GUARD_CYCLES	(ESP_UZEBOX_CORE_FREQUENCY)	/* 1 second */

/* ------------------------------------------------------------------------- */
/* Module state                                                               */
/* ------------------------------------------------------------------------- */
cu_state_esp_t esp_state;

/* Collapsed AT/runtime config now lives in esp_state. */
/* If you already define cu_esp_get_state() elsewhere, delete this one. */
cu_state_esp_t* cu_esp_get_state(void){
	return &esp_state;
}

/* ------------------------------------------------------------------------- */
/* Small helpers (keep local to this unit)                                    */
/* ------------------------------------------------------------------------- */
static inline const sint8* cu_esp_skip_ws(const sint8 *p){
	while(*p == ' ' || *p == '\t')
		p++;
	return p;
}

static inline const sint8* cu_esp_skip_ws8(const sint8 *p){
	return cu_esp_skip_ws(p);
}

static inline int cu_esp_expect_char(const sint8 **pp, char c){
	const sint8 *p = cu_esp_skip_ws(*pp);
	if(*p != (sint8)c)
		return 0;
	*pp = p + 1;
	return 1;
}

static inline int cu_esp_parse_comma(const sint8 **pp){
	const sint8 *p = cu_esp_skip_ws(*pp);
	if(*p != ',')
		return 0;
	*pp = cu_esp_skip_ws(p + 1);
	return 1;
}

static inline int cu_esp_expect_crlf(const sint8 *p){
	p = cu_esp_skip_ws(p);
	return (p[0] == '\r' && p[1] == '\n');
}

static int cu_esp_parse_u32_8(const sint8 *p, auint *out, const sint8 **endp){
	auint v = 0;
	auint any = 0;

	p = cu_esp_skip_ws8(p);

	while(*p >= '0' && *p <= '9'){
		any = 1;
		v = (v * 10u) + (auint)(*p - '0');
		p++;
	}
	if(!any)
		return 0;

	*out = v;
	if(endp)
		*endp = p;
	return 1;
}

static int cu_esp_parse_u16_dec(const sint8 **pp, int *out){
	int v = 0;
	const sint8 *p = cu_esp_skip_ws(*pp);

	if(*p < '0' || *p > '9')
		return 0;

	while(*p >= '0' && *p <= '9'){
		v = (v * 10) + (int)(*p - '0');
		if(v > 65535){
			v = 65535;
			while(*p >= '0' && *p <= '9')
				p++;
			break;
		}
		p++;
	}

	*pp = p;
	*out = v;
	return 1;
}

static int cu_esp_parse_s32_dec(const sint8 **pp, sint32 *out){
	const sint8 *p = cu_esp_skip_ws(*pp);
	sint32 neg = 0;
	sint32 v = 0;
	sint32 any = 0;

	if(*p == '-'){
		neg = 1;
		p++;
	}

	while(*p >= '0' && *p <= '9'){
		v = (v * 10) + (sint32)(*p - '0');
		p++;
		any = 1;
	}

	if(!any)
		return 0;

	*out = neg ? -v : v;
	*pp = cu_esp_skip_ws(p);
	return 1;
}

static int cu_esp_parse_quoted_str(const sint8 **pp, sint8 *dst, auint dst_sz, auint allow_empty){
	const sint8 *p = cu_esp_skip_ws(*pp);
	auint i = 0;

	if(dst_sz == 0 || *p != '"')
		return 0;
	p++;

	while(*p && *p != '"'){
		if(i + 1u < dst_sz)
			dst[i++] = *p;
		p++;
	}

	if(*p != '"')
		return 0;

	if(!allow_empty && i == 0)
		return 0;

	dst[i] = 0;
	p++; /* closing quote */

	*pp = p;
	return 1;
}

/* allow-empty variant used in a few places */
static int cu_esp_parse_quoted_str0(const sint8 **pp, sint8 *dst, auint dst_sz){
	return cu_esp_parse_quoted_str(pp, dst, dst_sz, 1);
}

static uint16 cu_esp_get_socket_local_port(ESP_SOCKET s){
	if(s == ESP_INVALID_SOCKET || s == ESP_SOCKET_ERROR)
		return 0u;

	{
		struct sockaddr_in sa;
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
		int slen = (int)sizeof(sa);
#else
		socklen_t slen = (socklen_t)sizeof(sa);
#endif
		memset(&sa, 0, sizeof(sa));
		if(getsockname(s, (struct sockaddr *)&sa, &slen) == 0 && sa.sin_family == AF_INET)
			return (uint16)ntohs(sa.sin_port);
	}

	return 0u;
}

static int cu_esp_parse_quoted_mac(const sint8 **pp, char out[18]){
	const sint8 *p = cu_esp_skip_ws(*pp);
	int i;

	if(*p != '"')
		return 0;
	p++;

	for(i = 0; i < 17; i++){
		char c = (char)*p++;
		if(i == 2 || i == 5 || i == 8 || i == 11 || i == 14){
			if(c != ':')
				return 0;
			out[i] = c;
			continue;
		}
		if(!isxdigit((unsigned char)c))
			return 0;
		if(c >= 'a' && c <= 'f')
			c = (char)(c - ('a' - 'A'));
		out[i] = c;
	}
	out[17] = 0;

	if(*p != '"')
		return 0;
	p++;

	*pp = p;
	return 1;
}

static inline int cu_esp_parse_bool01(const sint8 **pp, int *out){
	int v = 0;
	if(!cu_esp_parse_u16_dec(pp, &v))
		return 0;
	if(v != 0 && v != 1)
		return 0;
	*out = v;
	return 1;
}

static int cu_esp_parse_optional_link_prefix(const sint8 **pp, uint8 *link_out){
	/* Accepts either: <value...> (implies link 0) or <link>,<value...> in mux mode */
	const sint8 *p = *pp;
	const sint8 *save = p;
	auint a = 0;
	const sint8 *ep = NULL;

	if(!(esp_state.state & ESP_MUX)){
		*link_out = 0;
		return 1;
	}

	if(!cu_esp_parse_u32_8(p, &a, &ep)){
		*link_out = 0;
		return 1;
	}
	ep = cu_esp_skip_ws(ep);
	if(*ep != ','){
		/* single argument, treat as no link prefix */
		*pp = save;
		*link_out = 0;
		return 1;
	}
	if(a >= ESP_MAX_LINKS)
		return 0;

	*link_out = (uint8)a;
	*pp = ep + 1;
	return 1;
}

/* ------------------------------------------------------------------------- */
/* MUX-aware CONNECT/CLOSED notifications (ESP8266 style)                     */
/* ------------------------------------------------------------------------- */
static void cu_esp_tx_evt_connect(uint8 link){
	if(esp_state.state & ESP_MUX){
		cu_esp_txi((sint32)link);
		cu_esp_txp(",CONNECT\r\n");
	}else{
		cu_esp_txp("CONNECT\r\n");
	}
}

static void cu_esp_tx_evt_closed(uint8 link){
	if(esp_state.state & ESP_MUX){
		cu_esp_txi((sint32)link);
		cu_esp_txp(",CLOSED\r\n");
	}else{
		cu_esp_txp("CLOSED\r\n");
	}
}

static void cu_esp_begin_send_prompt(uint8 conn, uint32 len){
	esp_state.send_to_socket = (uint32)conn;
	esp_state.rx_await_bytes = len;
	esp_state.remaining_send_bytes = (auint)len;
	esp_state.write_buf_pos_in = 0;
	esp_state.user_input_mode = ESP_USER_MODE_SEND;
	cu_esp_txp("OK\r\n>");
}

static uint8 cu_esp_at_is_busy(void){
	for(uint32 i = 0u; i < ESP_MAX_LINKS; i++){
		if(esp_state.link_wait_ok[i])
			return 1u;
	}
	if(esp_state.wifi_join_pending || esp_state.dns_pending || esp_state.ping_pending || esp_state.send_prep_pending || esp_state.udp_send_resolve_pending)
		return 1u;
	return 0u;
}

static void cu_esp_service_net_state(void){
	uint32 ip_be = 0u;
	sint32 err = 0;

	cu_esp_net_tick();

	for(uint32 i = 0u; i < ESP_MAX_LINKS; i++){
		if(cu_esp_net_link_take_connected(i)){
			cu_esp_tx_evt_connect((uint8)i);
			if(esp_state.link_wait_ok[i]){
				esp_state.link_wait_ok[i] = 0u;
				cu_esp_txp_ok();
			}
		}
		if(cu_esp_net_link_take_error(i, &err)){
			(void)err;
			if(esp_state.link_wait_ok[i]){
				esp_state.link_wait_ok[i] = 0u;
				cu_esp_txp_error();
			}else{
				cu_esp_tx_evt_closed((uint8)i);
			}
		}
	}

	{
		sint16 prtt = -1;
		sint32 pr = cu_esp_ping_async_poll(&prtt);
		if(pr > 0){
			cu_esp_txp("+PING:");
			cu_esp_txi((sint32)prtt);
			cu_esp_txp("\r\n");
			cu_esp_txp_ok();
		}else if(pr < 0){
			cu_esp_txp("+PING:TIMEOUT\r\n");
			cu_esp_txp_error();
		}
	}

	{
		sint32 dr = cu_esp_dns_async_poll(&ip_be);
		if(dr > 0){
			struct in_addr ia;
			const char *ip = NULL;
			ia.s_addr = ip_be;
			ip = inet_ntoa(ia);
			cu_esp_txp("+CIPDOMAIN:");
			cu_esp_txp(ip ? ip : "0.0.0.0");
			cu_esp_txp("\r\n");
			cu_esp_txp_ok();
		}else if(dr < 0){
			cu_esp_txp_error();
		}
	}

	if(esp_state.send_prep_pending && esp_state.udp_send_resolve_ready){
		if(esp_state.udp_send_resolve_ready_ms && cu_esp_now_ms() < esp_state.udp_send_resolve_ready_ms)
			return;

		esp_state.udp_send_resolve_ready = 0u;

		if(esp_state.udp_send_resolve_err == 0 &&
		   esp_state.udp_send_resolve_sock < ESP_MAX_LINKS &&
		   esp_state.udp_send_resolve_sock == esp_state.send_to_socket){
			memset(&esp_state.udp_send_info[esp_state.udp_send_resolve_sock], 0,
			       sizeof(esp_state.udp_send_info[esp_state.udp_send_resolve_sock]));
			memcpy(&esp_state.udp_send_info[esp_state.udp_send_resolve_sock],
			       &esp_state.udp_send_resolve_info,
			       sizeof(esp_state.udp_send_info[esp_state.udp_send_resolve_sock]));
			esp_state.udp_send_override[esp_state.udp_send_resolve_sock] = 1u;
			cu_esp_begin_send_prompt(esp_state.udp_send_resolve_sock, esp_state.send_prep_len);
		}else{
			cu_esp_txp_error();
		}

		esp_state.send_prep_pending = 0u;
		esp_state.send_prep_len = 0u;
		memset(&esp_state.udp_send_resolve_info, 0, sizeof(esp_state.udp_send_resolve_info));
	}
}

/* "bad command" helper (some code calls cu_esp_at_txp_bad_command()) */
void cu_esp_at_txp_bad_command(void){
	cu_esp_txp_error();
}

/* ------------------------------------------------------------------------- */
/* Time                                                                       */
/* ------------------------------------------------------------------------- */
auint cu_esp_get_time_seconds(void){
	return (auint)time(NULL);
}


/* ------------------------------------------------------------------------- */
/* CIPBUF ring buffer helpers                                                 */
/* ------------------------------------------------------------------------- */
static void cu_esp_cipbuf_clear_link(cu_state_esp_t *es, uint8 link){
	if(link >= ESP_MAX_LINKS) return;
	es->cipbuf_in[link]	 = 0;
	es->cipbuf_out[link] = 0;
	es->cipbuf_len[link] = 0;
}

static void cu_esp_cipbuf_clear_all(cu_state_esp_t *es){
	for(uint8 i = 0; i < ESP_MAX_LINKS; i++)
		cu_esp_cipbuf_clear_link(es, i);
}

/* Drop-oldest policy if full; returns bytes accepted (always == len if link valid) */
static uint16 cu_esp_cipbuf_push(cu_state_esp_t *es, uint8 link, const uint8 *src, uint16 len){
	uint16 in_len = len;

	if(link >= ESP_MAX_LINKS)
		return 0;

	while(len--){
		if(es->cipbuf_len[link] >= ESP_CIPBUF_RX_CAP){
			es->cipbuf_out[link]++;
			if(es->cipbuf_out[link] >= ESP_CIPBUF_RX_CAP) es->cipbuf_out[link] = 0;
			es->cipbuf_len[link]--;
		}

		es->cipbuf_rx[link][es->cipbuf_in[link]] = *src++;
		es->cipbuf_in[link]++;
		if(es->cipbuf_in[link] >= ESP_CIPBUF_RX_CAP) es->cipbuf_in[link] = 0;
		es->cipbuf_len[link]++;
	}

	return in_len;
}

static uint16 cu_esp_cipbuf_avail(cu_state_esp_t *es, uint8 link){
	if(link >= ESP_MAX_LINKS) return 0;
	return es->cipbuf_len[link];
}

static uint16 cu_esp_cipbuf_pop(cu_state_esp_t *es, uint8 link, uint8 *dst, uint16 want){
	uint16 got = 0;

	if(link >= ESP_MAX_LINKS)
		return 0;

	while(got < want && es->cipbuf_len[link]){
		dst[got++] = es->cipbuf_rx[link][es->cipbuf_out[link]];

		es->cipbuf_out[link]++;
		if(es->cipbuf_out[link] >= ESP_CIPBUF_RX_CAP)
			es->cipbuf_out[link] = 0;

		es->cipbuf_len[link]--;
	}

	return got;
}

/* ------------------------------------------------------------------------- */
/* Timer update (delays + transparent flush)                                  */
/* ------------------------------------------------------------------------- */
auint cu_esp_update_timer_counts(auint cycle){

	if(cu_uart_route_is_host_serial() || cu_uart_route_is_tcp_serial() || cu_uart_route_is_midi())
		return 0;
	if(cu_uart_runtime_is_inert()){
		esp_state.last_cycle_tick = cycle;
		return esp_state.read_buf_pos_in;
	}

	cu_esp_service_net_state();

	auint tdelta = WRAP32(cycle - esp_state.last_cycle_tick);
	esp_state.last_cycle_tick = cycle;

	cu_esp_ap_join_tick(&esp_state, tdelta);

	/* Transparent mode flush / escape decision */
	if(esp_state.user_input_mode == ESP_USER_MODE_UNVARNISHED && esp_state.unvarnished_bytes){

		if(cycle < esp_state.unvarnished_end_cycle &&
		   (esp_state.unvarnished_end_cycle - cycle) > 100000UL){
			esp_state.unvarnished_end_cycle = cycle;
		}

		if(cycle >= esp_state.unvarnished_end_cycle){
			if(esp_state.num_plus == 3 && esp_state.unvarnished_bytes == 3){
				if(esp_state.write_buf[0] == '+' && esp_state.write_buf[1] == '+' && esp_state.write_buf[2] == '+'){
					print_message("ESP: +++ escape from transparent mode\n");
					esp_state.user_input_mode = ESP_USER_MODE_AT;
					esp_state.write_buf_pos_in = 0;
					esp_state.unvarnished_bytes = 0;
					esp_state.unvarnished_end_cycle = 0;
					esp_state.num_plus = 0;
					return esp_state.read_buf_pos_in;
				}
			}

			esp_state.unvarnished_end_cycle = WRAP32(cycle + ESP_UNVARNISHED_DELAY);
			cu_esp_net_send_unvarnished(esp_state.write_buf, esp_state.unvarnished_bytes);

			esp_state.write_buf_pos_in = 0;
			esp_state.unvarnished_bytes = 0;
			esp_state.num_plus = 0;
		}
	}

	for(uint8 i = 0; i < (uint8)CU_ARRLEN(esp_state.delay_pos); i++){
		if(!esp_state.delay_len[i])
			continue;
		if(esp_state.delay_len[i] <= tdelta)
			esp_state.delay_len[i] = 0;
		else
			esp_state.delay_len[i] -= tdelta;
	}

	for(uint8 i = 0; i < (uint8)CU_ARRLEN(esp_state.delay_pos); i++){
		if(esp_state.delay_len[i] && esp_state.delay_pos[i] == esp_state.read_buf_pos_out)
			return esp_state.read_buf_pos_out;
	}

	return esp_state.read_buf_pos_in;
}

auint cu_esp_atoi(char *str){
	return (auint)atoi(str);
}

/* ------------------------------------------------------------------------- */
/* Reset pin                                                                   */
/* ------------------------------------------------------------------------- */
void cu_esp_reset_pin(uint8 state, auint cycle){
	/*
	 * Raw UART routes (TCP SERIAL / HOST SERIAL / LOOPBACK / MIDI serial paths)
	 * are just external TX/RX links. They must not be coupled to the Uzebox-side
	 * ESP reset pin wiring on PORTD.3, otherwise ordinary ROM GPIO activity can
	 * tear down and recreate the UART backend mid-game.
	 */
	if(!cu_esp_config_live_ready())
		cu_esp_load_config();
	if(esp_state.serial_route != CU_ESP_SERIAL_ESP_MODULE)
		return;

	if(state && esp_state.reset_pin)
		return;

	if(!state){
		if(esp_state.reset_pin){
			esp_state.reset_pin = 0;
			esp_state.last_cycle_tick = cycle;
			cu_esp_reset_uart();
			if(esp_state.serial_route == CU_ESP_SERIAL_ESP_MODULE){
				cu_esp_runtime_shutdown();
				print_message("ESP: Shutdown\n");
			}
		}
	}else if(!esp_state.reset_pin){
		esp_state.reset_pin = 1;

		cu_esp_load_config();
		cu_esp_reset_uart();

		/*
		 * Raw UART endpoint routes are not tied to the emulated ESP reset pin.
		 * They represent a generic external serial device hanging off TX/RX, so
		 * bring them up immediately even if the ROM never drives the ESP reset
		 * line. This keeps HOST SERIAL / TCP SERIAL / MIDI usable for generic
		 * UART-linked software.
		 */
		if(esp_state.serial_route != CU_ESP_SERIAL_ESP_MODULE){
			cu_esp_apply_serial_route_live();
			return;
		}

		/*
		 * SerialRoute=0 only disconnects the UART route. EspEmulationModel=0 is
		 * the actual master disable for ESP module emulation. When both are
		 * disabled, keep the ESP backend fully inert and do not touch
		 * LAN/network/MIDI state.
		 */
		if((esp_state.serial_route == CU_ESP_SERIAL_DISCONNECTED) &&
		   (esp_state.emulation_model == 0u)){
			print_message("ESP: Disabled\n");
			return;
		}

		/* Real ESP8266 boots with CIPMUX=0 (single connection). */
		esp_state.state &= ~ESP_MUX;

		memset(esp_state.link_is_ssl, 0, sizeof(esp_state.link_is_ssl));
		memset(esp_state.ssl_auth_mode, 0, sizeof(esp_state.ssl_auth_mode));
		memset(esp_state.ssl_pki_num, 0, sizeof(esp_state.ssl_pki_num));
		memset(esp_state.ssl_ca_num, 0, sizeof(esp_state.ssl_ca_num));
		memset(esp_state.ssl_sni, 0, sizeof(esp_state.ssl_sni));
		memset(esp_state.ssl_common_name, 0, sizeof(esp_state.ssl_common_name));
		memset(esp_state.ssl_alpn_count, 0, sizeof(esp_state.ssl_alpn_count));
		memset(esp_state.ssl_alpn0, 0, sizeof(esp_state.ssl_alpn0));
		memset(esp_state.ssl_alpn1, 0, sizeof(esp_state.ssl_alpn1));
		memset(esp_state.ssl_psk_id, 0, sizeof(esp_state.ssl_psk_id));
		memset(esp_state.ssl_psk_key, 0, sizeof(esp_state.ssl_psk_key));
		memset(esp_state.ssl_ca_path, 0, sizeof(esp_state.ssl_ca_path));
		memset(esp_state.ssl_pki_cert_path, 0, sizeof(esp_state.ssl_pki_cert_path));
		memset(esp_state.ssl_pki_key_path, 0, sizeof(esp_state.ssl_pki_key_path));
		esp_state.server_max_conn = ESP_MAX_LINKS;

		for(int i = 0; i < ESP_GPIO_PIN_COUNT; i++){
			if(i == 0 || i == 1 || i == 3 || i == 9 || i == 10 || i == 16)
				esp_state.gpio_pullup[i] = 1;
			else
				esp_state.gpio_pullup[i] = 0;
		}

		cu_esp_lan_init(&esp_state);

		cu_esp_txp(start_up_string);

		if(esp_state.serial_route == CU_ESP_SERIAL_HOST_SERIAL)
			print_message("ESP: Start[Host Serial Mode]\n");
		else if(esp_state.serial_route == CU_ESP_SERIAL_TCP_SERIAL)
			print_message("ESP: Start[TCP Serial Mode]\n");
		else if(esp_state.serial_route == CU_ESP_SERIAL_HOST_MIDI)
			print_message("ESP: Start[Host MIDI Mode]\n");
		else if(esp_state.serial_route == CU_ESP_SERIAL_VIRTUAL_MIDI)
			print_message("ESP: Start[Virtual MIDI Mode]\n");
		else if(esp_state.emulation_model == 0)
			print_message("ESP: Disabled\n");
		else if(esp_state.emulation_model == 1)
			print_message("ESP: Start[ESP8266 Mode]\n");
		else if(esp_state.emulation_model == 2)
			print_message("ESP: Start[ESP32 Mode]\n");
		else
			print_message("ESP: Start[ESP32-ETH01 Mode]\n");
	}
}

/* ------------------------------------------------------------------------- */
/* AT: CWSAP / CWSAP_CUR / CWSAP_DEF                                          */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cwsap(sint8 *cmd_buf){
	const sint8 *p = (const sint8*)strchr((const char*)cmd_buf, '=');
	sint8 ssid[65];
	sint8 pass[65];
	int ch = 0;
	int enc = 0;

	if(!p){
		cu_esp_txp_error();
		return;
	}
	p++;

	if(!cu_esp_parse_quoted_str(&p, ssid, (auint)sizeof(ssid), 0) ||
	   !cu_esp_expect_char(&p, ',') ||
	   !cu_esp_parse_quoted_str(&p, pass, (auint)sizeof(pass), 1) ||
	   !cu_esp_expect_char(&p, ',') ||
	   !cu_esp_parse_u16_dec(&p, &ch) ||
	   !cu_esp_expect_char(&p, ',') ||
	   !cu_esp_parse_u16_dec(&p, &enc) ||
	   !cu_esp_expect_crlf(p)){
		cu_esp_txp_error();
		return;
	}

	snprintf((char *)esp_state.soft_ap_name, sizeof(esp_state.soft_ap_name), "%s", (char *)ssid);
	snprintf((char *)esp_state.soft_ap_pass, sizeof(esp_state.soft_ap_pass), "%s", (char *)pass);
	esp_state.soft_ap_channel = (uint32)ch;
	esp_state.soft_ap_encryption = (uint32)enc;
	esp_state.flash_dirty = 1;

	cu_esp_lan_on_softap_change(&esp_state);
	cu_esp_txp_ok();
}

/* ------------------------------------------------------------------------- */
/* AT: CIPMODE                                                                */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipmode(sint8 *cmd_buf){
	const sint8 *p = (const sint8*)strchr((const char*)cmd_buf, '?');
	const sint8 *e = (const sint8*)strchr((const char*)cmd_buf, '=');
	int v = 0;

	if(p && (!e || p < e)){
		cu_esp_txp("+CIPMODE:");
		cu_esp_txi((sint32)esp_state.cip_mode);
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(!e){
		cu_esp_txp_error();
		return;
	}
	e++;

	if(!cu_esp_parse_bool01(&e, &v) || !cu_esp_expect_crlf(e)){
		cu_esp_txp_error();
		return;
	}

	esp_state.cip_mode = (uint8)v;
	cu_esp_txp_ok();
}

/* ------------------------------------------------------------------------- */
/* AT: CWLAP                                                                  */
/* ------------------------------------------------------------------------- */
static uint32 cu_esp_cwlap_scan_delay_cycles(sint32 channel_filter, sint32 scan_type, sint32 scan_time_min, sint32 scan_time_max){
	sint32 channels = (channel_filter > 0) ? 1 : 11;
	sint32 per_chan_ms;

	if(scan_type == 1){
		per_chan_ms = ((scan_time_max > 0) ? scan_time_max : 360);
	}else{
		if(scan_time_min <= 0 || scan_time_max <= 0 || scan_time_min != scan_time_max)
			per_chan_ms = 120;
		else
			per_chan_ms = scan_time_max;
	}

	if(per_chan_ms < 1)
		per_chan_ms = 1;
	if(channels < 1)
		channels = 1;
	return (uint32)per_chan_ms * (uint32)channels * ESP_AT_MS_DELAY;
}

void cu_esp_at_cwlapopt(sint8 *cmd_buf){
	const sint8 *p = cmd_buf + 12; /* after "AT+CWLAPOPT" */
	sint32 reserved = 0;
	sint32 print_mask = 0;
	sint32 rssi_filter = -100;
	sint32 auth_mask = 0xFFFF;

	p = cu_esp_skip_ws(p);
	if(*p != '='){
		cu_esp_txp_error();
		return;
	}
	p++;

	if(!cu_esp_parse_s32_dec(&p, &reserved) || !cu_esp_parse_comma(&p) || !cu_esp_parse_s32_dec(&p, &print_mask)){
		cu_esp_txp_error();
		return;
	}
	if(cu_esp_parse_comma(&p)){
		if(!cu_esp_parse_s32_dec(&p, &rssi_filter)){
			cu_esp_txp_error();
			return;
		}
		if(cu_esp_parse_comma(&p)){
			if(!cu_esp_parse_s32_dec(&p, &auth_mask)){
				cu_esp_txp_error();
				return;
			}
		}
	}
	if(!cu_esp_expect_crlf(p)){
		cu_esp_txp_error();
		return;
	}
	if((reserved != 0 && reserved != 1) || print_mask < 0 || print_mask > 0x07FF ||
	   rssi_filter < -100 || rssi_filter > 40 || auth_mask < 0 || auth_mask > 0xFFFF){
		cu_esp_txp_error();
		return;
	}

	esp_state.cwlap_sort_rssi = (uint8)reserved;
	esp_state.cwlap_print_mask = (uint16)print_mask;
	esp_state.cwlap_rssi_filter = (sint16)rssi_filter;
	esp_state.cwlap_authmask = (uint16)auth_mask;
	cu_esp_txp_ok();
}

void cu_esp_at_cwlap(sint8 *cmd_buf){
	const sint8 *p = cmd_buf + 8; /* after "AT+CWLAP" */
	sint8 ssid_filter[129];
	char mac_filter[18];
	sint32 channel_filter = -1;
	sint32 scan_type = 0;
	sint32 scan_time_min = 0;
	sint32 scan_time_max = 0;
	uint8 have_scan_type = 0u;
	uint8 have_scan_time_min = 0u;
	uint8 have_scan_time_max = 0u;
	cu_esp_cwlap_query_t q;

	memset(&q, 0, sizeof(q));
	ssid_filter[0] = '\0';
	mac_filter[0] = '\0';
	p = cu_esp_skip_ws(p);

	if(*p == '='){
		p++;
		p = cu_esp_skip_ws(p);
		if(*p == '"'){
			if(!cu_esp_parse_quoted_str0(&p, ssid_filter, (auint)sizeof(ssid_filter))){
				cu_esp_txp_error();
				return;
			}
			if(ssid_filter[0] != '\0')
				q.ssid = (const char *)ssid_filter;
		}
		if(*p == ','){
			p++;
			p = cu_esp_skip_ws(p);
			if(*p == '"'){
				if(!cu_esp_parse_quoted_mac(&p, mac_filter)){
					cu_esp_txp_error();
					return;
				}
				if(mac_filter[0] != '\0')
					q.bssid = (const char *)mac_filter;
			}
			if(*p == ','){
				p++;
				p = cu_esp_skip_ws(p);
				if((*p >= '0' && *p <= '9') || *p == '-'){
					if(!cu_esp_parse_s32_dec(&p, &channel_filter)){
						cu_esp_txp_error();
						return;
					}
					q.channel = channel_filter;
				}
				if(*p == ','){
					p++;
					p = cu_esp_skip_ws(p);
					if((*p >= '0' && *p <= '9') || *p == '-'){
						if(!cu_esp_parse_s32_dec(&p, &scan_type)){
							cu_esp_txp_error();
							return;
						}
						have_scan_type = 1u;
						q.scan_type = scan_type;
					}
					if(*p == ','){
						p++;
						p = cu_esp_skip_ws(p);
						if((*p >= '0' && *p <= '9') || *p == '-'){
							if(!cu_esp_parse_s32_dec(&p, &scan_time_min)){
								cu_esp_txp_error();
								return;
							}
							have_scan_time_min = 1u;
							q.scan_time_min = scan_time_min;
						}
						if(*p == ','){
							p++;
							p = cu_esp_skip_ws(p);
							if((*p >= '0' && *p <= '9') || *p == '-'){
								if(!cu_esp_parse_s32_dec(&p, &scan_time_max)){
									cu_esp_txp_error();
									return;
								}
								have_scan_time_max = 1u;
								q.scan_time_max = scan_time_max;
							}
						}
					}
				}
			}
		}
		if(!cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}
	}else if(!cu_esp_expect_crlf(p)){
		cu_esp_txp_error();
		return;
	}

	if(channel_filter != -1 && (channel_filter < 1 || channel_filter > 14)){
		cu_esp_txp_error();
		return;
	}
	if(have_scan_type && scan_type != 0 && scan_type != 1){
		cu_esp_txp_error();
		return;
	}
	if(have_scan_time_min && (scan_time_min < 0 || scan_time_min > 1500)){
		cu_esp_txp_error();
		return;
	}
	if(have_scan_time_max && (scan_time_max < 0 || scan_time_max > 1500)){
		cu_esp_txp_error();
		return;
	}
	if((have_scan_time_min || have_scan_time_max) && !have_scan_type){
		cu_esp_txp_error();
		return;
	}

	q.rssi_filter = esp_state.cwlap_rssi_filter;
	q.authmask = esp_state.cwlap_authmask;
	q.print_mask = esp_state.cwlap_print_mask;
	q.sort_enable = esp_state.cwlap_sort_rssi;

	esp_state.state |= ESP_LIST_APS;
	cu_esp_timed_stall(cu_esp_cwlap_scan_delay_cycles(channel_filter,
		have_scan_type ? scan_type : 0,
		have_scan_time_min ? scan_time_min : 0,
		have_scan_time_max ? scan_time_max : 0));
	cu_esp_ap_scan_emit(&esp_state, &q);
	cu_esp_txp_ok();
}

/* ------------------------------------------------------------------------- */
/* AT: CIPSEND                                                                */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipsend(sint8 *cmd_buf){
	const sint8 *p = cmd_buf + 10; /* after "AT+CIPSEND" */
	int conn = 0;
	int len = 0;
	sint8 host[129];
	int port = 0;
	uint8 have_override = 0u;

	p = cu_esp_skip_ws(p);

	if(p[0] == '?' && p[1] == '\r' && p[2] == '\n'){
		if((esp_state.state & ESP_AP_CONNECTED) && (esp_state.socks[0] != ESP_INVALID_SOCKET))
			cu_esp_txp_ok();
		else
			cu_esp_txp_error();
		return;
	}

	if(p[0] == '\r' && p[1] == '\n'){
		if(!(esp_state.state & ESP_AP_CONNECTED) || esp_state.socks[0] == ESP_INVALID_SOCKET){
			cu_esp_txp_error();
			return;
		}

		print_message("ESP Starting Transparent Transmission\n");

		esp_state.user_input_mode = ESP_USER_MODE_UNVARNISHED;
		esp_state.unvarnished_end_cycle = 0;
		esp_state.write_buf_pos_in = 0;
		esp_state.unvarnished_bytes = 0;

		esp_state.last_plus = esp_state.last_cycle_tick;
		esp_state.num_plus = 0;

		cu_esp_txp(">");
		return;
	}

	if(!cu_esp_expect_char(&p, '=')){
		cu_esp_txp_error();
		return;
	}

	if(esp_state.state & ESP_MUX){
		if(!cu_esp_parse_u16_dec(&p, &conn) || conn < 0 || conn > 3 || !cu_esp_expect_char(&p, ',')){
			cu_esp_txp_error();
			return;
		}
	}else{
		conn = 0;
	}

	if(!cu_esp_parse_u16_dec(&p, &len) || len <= 0 || len >= (int)sizeof(esp_state.write_buf)){
		cu_esp_txp_error();
		return;
	}

	if(*p == ','){
		p++;
		if(esp_state.protocol[conn] != ESP_PROTO_UDP){
			cu_esp_txp_error();
			return;
		}
		if(!cu_esp_parse_quoted_str0(&p, host, (auint)sizeof(host)) || !cu_esp_expect_char(&p, ',') ||
		   !cu_esp_parse_u16_dec(&p, &port) || port < 0){
			cu_esp_txp_error();
			return;
		}
		have_override = 1u;
	}

	if(!cu_esp_expect_crlf(p)){
		cu_esp_txp_error();
		return;
	}

	if(!(esp_state.state & ESP_AP_CONNECTED) ||
	   (esp_state.socks[conn] == ESP_INVALID_SOCKET && !cu_esp_lan_virtual_link_open(&esp_state, (uint32)conn))){
		cu_esp_txp_error();
		return;
	}

	if(esp_state.send_prep_pending || esp_state.udp_send_resolve_pending){
		cu_esp_txp_error();
		return;
	}

	if(have_override){
		if(cu_esp_lan_virtual_link_open(&esp_state, (uint32)conn)){
			cu_esp_txp_error();
			return;
		}
		if(cu_esp_udp_send_resolve_async_start((uint32)conn, (const char *)host, (uint16)port) != 0){
			cu_esp_txp_error();
			return;
		}
		esp_state.send_to_socket = (uint32)conn;
		esp_state.send_prep_pending = 1u;
		esp_state.send_prep_len = (uint32)len;
		return;
	}

	cu_esp_begin_send_prompt((uint8)conn, (uint32)len);
}



/* ------------------------------------------------------------------------- */
/* AT: CWJAP / CWJAP_CUR / CWJAP_DEF                                          */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cwjap(sint8 *cmd_buf){
	const sint8 *p = cmd_buf + 8; /* after "AT+CWJAP" */
	sint8 ssid[65];
	sint8 pass[65];
	int save_def = 0;

	if(!strncmp((const char *)p, "?\r\n", 3) ||
	   !strncmp((const char *)p, "_CUR?\r\n", 7) ||
	   !strncmp((const char *)p, "_DEF?\r\n", 7)){

		sint8 ap_buffer[256];

		if(cu_esp_ap_query_join(&esp_state, ap_buffer, (auint)sizeof(ap_buffer)) == 0){
			cu_esp_txp((const char *)ap_buffer);
		}else{
			cu_esp_txp_error();
		}
		return;
	}

	if(p[0] == '='){
		p++;
	}else if(!strncmp((const char *)p, "_CUR=", 5)){
		p += 5;
	}else if(!strncmp((const char *)p, "_DEF=", 5)){
		p += 5;
		save_def = 1;
	}else{
		cu_esp_txp_error();
		return;
	}

	if(!cu_esp_parse_quoted_str(&p, ssid, (auint)sizeof(ssid), 0) ||
	   !cu_esp_expect_char(&p, ',') ||
	   !cu_esp_parse_quoted_str0(&p, pass, (auint)sizeof(pass)) ||
	   !cu_esp_expect_crlf(p)){
		cu_esp_txp_error();
		return;
	}

	if(save_def)
		esp_state.flash_dirty = 1;

	if(cu_esp_ap_start_join(&esp_state, (const char *)ssid, (const char *)pass, NULL) != 0){
		cu_esp_txp_error();
		return;
	}
}

/* ------------------------------------------------------------------------- */
/* AT: CWMODE / CWMODE_CUR / CWMODE_DEF                                       */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cwmode(sint8 *cmd_buf){
	const sint8 *p = cmd_buf + 9; /* after "AT+CWMODE" */
	int mode = 0;
	int save_def = 0;

	p = cu_esp_skip_ws(p);

	if(p[0] == '?' && p[1] == '\r' && p[2] == '\n'){
		cu_esp_txp("+CWMODE:");
		cu_esp_txi((sint32)esp_state.wifi_mode);
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(p[0] == '=' && p[1] == '?' && p[2] == '\r' && p[3] == '\n'){
		cu_esp_txp("+CWMODE:(1-3)\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(p[0] == '='){
		p++;
	}else if(!strncmp((const char *)p, "_CUR=", 5)){
		p += 5;
	}else if(!strncmp((const char *)p, "_DEF=", 5)){
		p += 5;
		save_def = 1;
	}else{
		cu_esp_txp_error();
		return;
	}

	if(!cu_esp_parse_u16_dec(&p, &mode) || mode < 1 || mode > 3 || !cu_esp_expect_crlf(p)){
		cu_esp_txp_error();
		return;
	}

	esp_state.wifi_mode = (uint8)mode;
	if(save_def)
		esp_state.flash_dirty = 1;

	cu_esp_lan_on_cwmode_change(&esp_state);
	cu_esp_txp_ok();
}

/* ------------------------------------------------------------------------- */
/* AT / ATE                                                                   */
/* ------------------------------------------------------------------------- */
void cu_esp_at(void){
	cu_esp_txp_ok();
}

void cu_esp_at_ate(sint8 *cmd_buf){
	if(!strncmp("0\r\n", (const char*)&cmd_buf[3], 3)){
		esp_state.state &= ~ESP_ECHO;
		cu_esp_txp_ok();
	}else if(!strncmp("1\r\n", (const char*)&cmd_buf[3], 3)){
		esp_state.state |= ESP_ECHO;
		cu_esp_txp_ok();
	}else if(!strncmp("?\r\n", (const char*)&cmd_buf[3], 3)){
		cu_esp_txp_ok();
	}else{
		cu_esp_txp_error();
	}
}

/* ------------------------------------------------------------------------- */
/* AT: CIPSTART                                                               */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipstart(sint8 *cmd_buf){
	const sint8 *p = cmd_buf + 11; /* after "AT+CIPSTART" */
	int conn = 0;
	int port = 0;
	int local_port = 0;
	int udp_mode = 0;
	sint32 type = 0;
	sint8 proto[8];
	sint8 host[129];
	sint8 local_ip[64];
	uint8 want_ssl = 0;
	uint8 is_udp = 0u;

	if(strstr((const char*)cmd_buf, "?\r\n") != NULL){
		if(esp_state.state & ESP_AP_CONNECTED)
			cu_esp_txp_ok();
		else
			cu_esp_txp_error();
		return;
	}

	if(!(esp_state.state & ESP_AP_CONNECTED)){
		cu_esp_txp_error();
		return;
	}

	if(!cu_esp_expect_char(&p, '=')){
		cu_esp_txp_error();
		return;
	}

	if(esp_state.state & ESP_MUX){
		if(!cu_esp_parse_u16_dec(&p, &conn) || conn < 0 || conn > 3 || !cu_esp_expect_char(&p, ',')){
			cu_esp_txp_error();
			return;
		}
	}else{
		conn = 0;
	}

	if(!cu_esp_parse_quoted_str(&p, proto, (auint)sizeof(proto), 0) || !cu_esp_expect_char(&p, ',')){
		cu_esp_txp_error();
		return;
	}

	if(!strcmp((char *)proto, "TCP")){
		type = ESP_PROTO_TCP;
		want_ssl = 0;
	}else if(!strcmp((char *)proto, "UDP")){
		type = ESP_PROTO_UDP;
		want_ssl = 0;
		is_udp = 1u;
	}else if(!strcmp((char *)proto, "SSL")){
		type = ESP_PROTO_SSL;
		want_ssl = 1;
	}else{
		cu_esp_txp_error();
		return;
	}

	if(is_udp){
		if(!cu_esp_parse_quoted_str0(&p, host, (auint)sizeof(host)) || !cu_esp_expect_char(&p, ',')){
			cu_esp_txp_error();
			return;
		}
	}else{
		if(!cu_esp_parse_quoted_str(&p, host, (auint)sizeof(host), 0) || !cu_esp_expect_char(&p, ',')){
			cu_esp_txp_error();
			return;
		}
	}

	if(!cu_esp_parse_u16_dec(&p, &port) || port < 0){
		cu_esp_txp_error();
		return;
	}

	if(is_udp && *p == ','){
		p++;
		if(*p != ','){
			if(!cu_esp_parse_u16_dec(&p, &local_port) || local_port < 0){
				cu_esp_txp_error();
				return;
			}
		}

		if(*p == ','){
			p++;
			if(*p != ',' && *p != '\r'){
				if(!cu_esp_parse_u16_dec(&p, &udp_mode) || udp_mode < 0 || udp_mode > 2){
					cu_esp_txp_error();
					return;
				}
			}

			if(*p == ','){
				p++;
				if(*p != '\r'){
					if(!cu_esp_parse_quoted_str0(&p, local_ip, (auint)sizeof(local_ip))){
						cu_esp_txp_error();
						return;
					}
				}
			}
		}
	}

	if(!cu_esp_expect_crlf(p)){
		cu_esp_txp_error();
		return;
	}

	if(!is_udp && port <= 0){
		cu_esp_txp_error();
		return;
	}

	if(is_udp && udp_mode != 0 && local_port <= 0){
		cu_esp_txp_error();
		return;
	}

	if(esp_state.socks[conn] != ESP_INVALID_SOCKET || cu_esp_lan_virtual_link_present(&esp_state, (uint32)conn)){
		cu_esp_txp_error();
		return;
	}

	if(want_ssl && cu_esp_ssl_link_busy((uint32)conn)){
		cu_esp_txp_error();
		return;
	}

	esp_state.protocol[conn] = (uint32)type;
	esp_state.link_is_ssl[conn] = want_ssl;
	esp_state.link_wait_ok[conn] = 1u;

	if(cu_esp_net_connect_ex(host, (uint32)conn, (uint32)port, (uint32)type, (uint32)local_port, (uint32)udp_mode) != 0){
		esp_state.link_wait_ok[conn] = 0u;
		esp_state.link_is_ssl[conn] = 0;
		cu_esp_txp_error();
	}
}



/* ------------------------------------------------------------------------- */
/* AT: IPR (deprecated wrapper for CIOBAUD)                                   */
/* ------------------------------------------------------------------------- */
void cu_esp_at_ipr(sint8 *cmd_buf){
	auint narg = 0;
	sscanf((char *)&cmd_buf[7], "%u", (unsigned *)&narg);
	snprintf((char *)cmd_buf, 256, "AT+CIOBAUD=%u\r\n", (unsigned)narg);
	cu_esp_at_ciobaud(cmd_buf);
}

/* ------------------------------------------------------------------------- */
/* AT: CIPCLOSE                                                               */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipclose(sint8 *cmd_buf){

	if(!(esp_state.state & ESP_MUX)){
		if(strstr((const char*)cmd_buf, "\r\n") == NULL){
			cu_esp_txp_error();
			return;
		}
		cu_esp_close_socket(0);
		esp_state.link_is_ssl[0] = 0;
		cu_esp_tx_evt_closed(0);
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();
		return;
	}

	{
		const sint8 *e = (const sint8*)strchr((const char*)cmd_buf, '=');
		const sint8 *ep = NULL;
		auint link = 0;

		if(!e){
			cu_esp_txp_error();
			return;
		}
		e++;

		if(!cu_esp_parse_u32_8(e, &link, &ep) || !cu_esp_expect_crlf(ep) || ((link > 3u) && (link != 5u))){
			cu_esp_txp_error();
			return;
		}

		if(link == 5u){
			for(uint32 i = 0; i < 4; i++){
				cu_esp_close_socket(i);
				esp_state.link_is_ssl[i] = 0;
			}
			for(uint8 i = 0; i < 4; i++)
				cu_esp_tx_evt_closed(i);
			cu_esp_txp_ok();
			return;
		}

		cu_esp_close_socket((uint32)link);
		esp_state.link_is_ssl[link] = 0;
		cu_esp_tx_evt_closed((uint8)link);
		cu_esp_txp_ok();
	}
}

/* ------------------------------------------------------------------------- */
/* AT: CIPSTATUS                                                              */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipstatus(sint8 *cmd_buf){
	(void)cmd_buf;
	uint32 stat = 1u;
	uint8 any_link = 0u;

	for(uint32 i = 0u; i < ESP_MAX_LINKS; i++){
		if(esp_state.socks[i] != ESP_INVALID_SOCKET || esp_state.link_state[i] != CU_ESP_LS_IDLE){
			any_link = 1u;
			break;
		}
	}

	if(esp_state.state & ESP_AP_CONNECTED)
		stat = any_link ? 3u : 2u;
	else if(any_link)
		stat = 4u;

	cu_esp_txp("STATUS:");
	cu_esp_txi((sint32)stat);
	cu_esp_txp("\r\n");

	for(uint32 i = 0; i < ESP_MAX_LINKS; i++){
		char line[192];
		const char *rip = "0.0.0.0";
		uint16 rport = 0u;
		uint16 lport = 0u;
		uint8 tetype = 0u;

		if(esp_state.socks[i] == ESP_INVALID_SOCKET)
			continue;

		if(esp_state.sock_info[i].sin_family == AF_INET){
			rip = inet_ntoa(esp_state.sock_info[i].sin_addr);
			rport = (uint16)ntohs(esp_state.sock_info[i].sin_port);
		}

		if(esp_state.protocol[i] == ESP_PROTO_UDP && esp_state.udp_local_port[i] != 0u)
			lport = esp_state.udp_local_port[i];
		else
			lport = cu_esp_get_socket_local_port(esp_state.socks[i]);

		if(esp_state.link_is_server[i])
			tetype = 1u;

		if(esp_state.link_is_ssl[i]){
			snprintf(line, sizeof(line), "+CIPSTATUS:%lu,\"SSL\",\"%s\",%u,%u,%u\r\n",
				(unsigned long)i, rip ? rip : "0.0.0.0", (unsigned)rport, (unsigned)lport, (unsigned)tetype);
		}else if(esp_state.protocol[i] == ESP_PROTO_UDP){
			snprintf(line, sizeof(line), "+CIPSTATUS:%lu,\"UDP\",\"%s\",%u,%u,%u\r\n",
				(unsigned long)i, rip ? rip : "0.0.0.0", (unsigned)rport, (unsigned)lport, (unsigned)tetype);
		}else{
			snprintf(line, sizeof(line), "+CIPSTATUS:%lu,\"TCP\",\"%s\",%u,%u,%u\r\n",
				(unsigned long)i, rip ? rip : "0.0.0.0", (unsigned)rport, (unsigned)lport, (unsigned)tetype);
		}
		cu_esp_txp(line);
	}

	cu_esp_txp_ok();
}



/* ------------------------------------------------------------------------- */
/* AT: CIPSERVERMAXCONN                                                       */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipservermaxconn(sint8 *cmd_buf){
	const sint8 *q = (const sint8*)strchr((const char*)cmd_buf, '?');
	const sint8 *e = (const sint8*)strchr((const char*)cmd_buf, '=');

	if(q && (!e || q < e)){
		cu_esp_txp("+CIPSERVERMAXCONN:");
		cu_esp_txi((sint32)esp_state.server_max_conn);
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(!e){
		cu_esp_txp_error();
		return;
	}
	e++;

	{
		int v = 0;
		if(!cu_esp_parse_u16_dec(&e, &v) || !cu_esp_expect_crlf(e) || v < 1 || v > ESP_MAX_LINKS){
			cu_esp_txp_error();
			return;
		}
		esp_state.server_max_conn = (uint8)v;
		cu_esp_txp_ok();
	}
}

/* ------------------------------------------------------------------------- */
/* AT: CIPSERVER                                                              */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipserver(sint8 *cmd_buf){
	const char *cmd = (const char*)cmd_buf;
	const char *p;
	uint32 mode_u32 = 0;
	uint32 port_u32 = 0;
	uint16 port;

	p = strstr(cmd, "AT+CIPSERVER");
	if(!p){
		cu_esp_at_txp_bad_command();
		return;
	}
	p += 12;

	while(*p == ' ' || *p == '	') p++;

	if(*p == '=' && p[1] == '?'){
		cu_esp_txp("+CIPSERVER:(0,1),(1-65535)\r\n\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(*p == '?'){
		uint16 qport = esp_state.server_last_port ? esp_state.server_last_port : 333u;
		uint32 running = (esp_state.listen_socket != ESP_INVALID_SOCKET) ? 1u : 0u;
		if(esp_state.listen_socket != ESP_INVALID_SOCKET && esp_state.listen_port != 0u)
			qport = esp_state.listen_port;
		else if(esp_state.server_last_port != 0u)
			qport = esp_state.server_last_port;
		{
			char out[64];
			snprintf(out, sizeof(out), "+CIPSERVER:%lu,%u\r\n\r\n", (unsigned long)running, (unsigned)qport);
			cu_esp_txp(out);
		}
		cu_esp_txp_ok();
		return;
	}

	if(*p != '='){
		cu_esp_at_txp_bad_command();
		return;
	}
	p++;

	while(*p == ' ' || *p == '	') p++;
	if(*p < '0' || *p > '9'){
		cu_esp_at_txp_bad_command();
		return;
	}
	while(*p >= '0' && *p <= '9'){
		mode_u32 = (mode_u32 * 10u) + (uint32)(*p - '0');
		p++;
	}
	while(*p == ' ' || *p == '	') p++;

	port_u32 = (uint32)(esp_state.server_last_port ? esp_state.server_last_port : 333u);
	if(*p == ','){
		p++;
		while(*p == ' ' || *p == '	') p++;
		if(*p < '0' || *p > '9'){
			cu_esp_at_txp_bad_command();
			return;
		}
		port_u32 = 0;
		while(*p >= '0' && *p <= '9'){
			port_u32 = (port_u32 * 10u) + (uint32)(*p - '0');
			p++;
		}
		while(*p == ' ' || *p == '	') p++;
	}

	while(*p && *p != '\r' && *p != '\n') p++;

	if(mode_u32 > 1u || port_u32 < 1u || port_u32 > 65535u){
		cu_esp_txp_error();
		return;
	}
	port = (uint16)port_u32;

	if(!(esp_state.state & ESP_MUX)){
		cu_esp_txp_error();
		return;
	}

	if(mode_u32 == 0u){
		(void)cu_esp_listen(0u);
		for(uint32 i = 0; i < ESP_MAX_LINKS; i++){
			cu_esp_close_socket(i);
			esp_state.link_is_ssl[i] = 0;
		}
		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		cu_esp_txp_ok();
		return;
	}

	if(cu_esp_listen((uint32)port) != 0){
		cu_esp_txp_error();
		return;
	}

	esp_state.server_last_port = port;
	cu_esp_timed_stall(ESP_AT_OK_DELAY);
	cu_esp_txp_ok();
}

/* ------------------------------------------------------------------------- */
/* AT: CIPMUX                                                                 */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipmux(sint8 *cmd_buf){
	const sint8 *p = cmd_buf + 9;
	int v = 0;

	p = cu_esp_skip_ws(p);
	if(p[0] == '?' && p[1] == '\r' && p[2] == '\n'){
		cu_esp_txp("+CIPMUX:");
		cu_esp_txi((esp_state.state & ESP_MUX) ? 1 : 0);
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(!cu_esp_expect_char(&p, '=') || !cu_esp_parse_bool01(&p, &v) || !cu_esp_expect_crlf(p)){
		cu_esp_txp_error();
		return;
	}

	if(v == 0){
		esp_state.state &= ~ESP_MUX;
		for(sint32 s = 1; s < 4; s++){
			cu_esp_close_socket((uint32)s);
			cu_esp_cipbuf_clear_link(&esp_state, (uint8)s);
			esp_state.link_is_ssl[s] = 0;
		}
	}else{
		esp_state.state |= ESP_MUX;
	}

	cu_esp_txp_ok();
}

/* ------------------------------------------------------------------------- */
/* AT: "this no fun"                                                          */
/* ------------------------------------------------------------------------- */
void cu_esp_at_bad_command(void){
	cu_esp_txp_error();
}

/* ------------------------------------------------------------------------- */
/* AT: CWQAP                                                                  */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cwqap(sint8 *cmd_buf){
	(void)cmd_buf;

	cu_esp_ap_disconnect(&esp_state, 1u);
	cu_esp_txp("WIFI DISCONNECT\r\n");
	cu_esp_txp_ok();
}

/* ------------------------------------------------------------------------- */
/* AT: GSLP                                                                   */
/* ------------------------------------------------------------------------- */
void cu_esp_at_gslp(sint8 *cmd_buf){
	const sint8 *p = (const sint8*)strchr((const char*)cmd_buf, '=');
	int usec = 0;

	if(!p){
		cu_esp_txp_error();
		return;
	}
	p++;

	if(!cu_esp_parse_u16_dec(&p, &usec) || !cu_esp_expect_crlf(p)){
		cu_esp_txp_error();
		return;
	}
	cu_esp_timed_stall(ESP_AT_MS_DELAY * (auint)usec);
}

/* ------------------------------------------------------------------------- */
/* IPv4 helpers for DHCP AT commands                                          */
/* ------------------------------------------------------------------------- */
static uint32 cu_esp_at_ipv4_to_be(const char *ipstr, uint32 fallback_be)
{
	if(ipstr == NULL || ipstr[0] == 0)
		return fallback_be;

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	{
		unsigned long x = inet_addr(ipstr);
		if(x == INADDR_NONE && strcmp(ipstr, "255.255.255.255") != 0)
			return fallback_be;
		return (uint32)x;
	}
#else
	{
		struct in_addr addr;
		if(inet_pton(AF_INET, ipstr, &addr) == 1)
			return addr.s_addr;
	}
	return fallback_be;
#endif
}

static void cu_esp_at_ipv4_be_to_str(uint32 be, char *out, size_t out_sz)
{
	struct in_addr addr;
	const char *p;

	if(out == NULL || out_sz == 0u)
		return;
	addr.s_addr = be;
	p = inet_ntoa(addr);
	if(p == NULL)
		p = "0.0.0.0";
	snprintf(out, out_sz, "%s", p);
}

/* ------------------------------------------------------------------------- */
/* AT: CWLIF / CWDHCP / CWDHCPS                                               */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cwlif(sint8 *cmd_buf){
	(void)cmd_buf;
	cu_esp_timed_stall(ESP_AT_OK_DELAY);
	cu_esp_ap_emit_station_list(&esp_state);
	cu_esp_txp_ok();
}

void cu_esp_at_cwdhcp(sint8 *cmd_buf){
	const sint8 *p = cmd_buf + 9; /* after "AT+CWDHCP" */
	sint32 operate = 0;
	sint32 mode = 0;
	uint32 state = 0u;

	if(!strncmp((const char *)p, "?\r\n", 3) ||
	   !strncmp((const char *)p, "_CUR?\r\n", 7) ||
	   !strncmp((const char *)p, "_DEF?\r\n", 7)){
		if(esp_state.lan.dhcp_enable_sta)
			state |= 1u;
		if(esp_state.lan.dhcp_enable_ap)
			state |= 2u;
		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		cu_esp_txp("+CWDHCP:");
		cu_esp_txi((sint32)state);
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(!strncmp((const char *)p, "=?\r\n", 4) ||
	   !strncmp((const char *)p, "_CUR=?\r\n", 8) ||
	   !strncmp((const char *)p, "_DEF=?\r\n", 8)){
		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		cu_esp_txp("+CWDHCP:(0-1),(1-3)\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(p[0] == '='){
		p++;
	}else if(!strncmp((const char *)p, "_CUR=", 5)){
		p += 5;
	}else if(!strncmp((const char *)p, "_DEF=", 5)){
		p += 5;
	}else{
		cu_esp_txp_error();
		return;
	}

	if(!cu_esp_parse_u16_dec(&p, &operate) ||
	   !cu_esp_expect_char(&p, ',') ||
	   !cu_esp_parse_u16_dec(&p, &mode) ||
	   !cu_esp_expect_crlf(p) ||
	   (operate < 0) || (operate > 1) ||
	   (mode < 1) || (mode > 3)){
		cu_esp_txp_error();
		return;
	}

	if(mode & 1){
		esp_state.lan.dhcp_enable_sta = (uint8)operate;
	}
	if(mode & 2){
		esp_state.lan.dhcp_enable_ap = (uint8)operate;
	}

	esp_state.flash_dirty = 1u;

	cu_esp_timed_stall(ESP_AT_OK_DELAY);
	cu_esp_txp_ok();
}

void cu_esp_at_cwdhcps(sint8 *cmd_buf){
	const sint8 *p = cmd_buf + 10; /* after "AT+CWDHCPS" */
	char ip0[24];
	char ip1[24];

	if(!strncmp((const char *)p, "?\r\n", 3)){
		cu_esp_at_ipv4_be_to_str(esp_state.lan.pool_start_be, ip0, sizeof(ip0));
		cu_esp_at_ipv4_be_to_str(esp_state.lan.pool_end_be, ip1, sizeof(ip1));
		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		cu_esp_txp("+CWDHCPS:");
		cu_esp_txi(5);
		cu_esp_txp(",\"");
		cu_esp_txp(ip0);
		cu_esp_txp("\",\"");
		cu_esp_txp(ip1);
		cu_esp_txp("\"\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(!strncmp((const char *)p, "=?\r\n", 4)){
		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		cu_esp_txp("+CWDHCPS:(0-1),(1-2880),<start IP>,<end IP>\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(p[0] == '='){
		sint32 enable = 0;
		sint32 lease_min = 0;
		sint8 start_ip[64];
		sint8 end_ip[64];
		uint32 start_be;
		uint32 end_be;
		uint32 ap_be;
		uint32 mask_be;
		uint32 net_host;

		p++;
		if(!cu_esp_parse_u16_dec(&p, &enable)){
			cu_esp_txp_error();
			return;
		}
		if(enable == 0){
			if(!cu_esp_expect_crlf(p)){
				cu_esp_txp_error();
				return;
			}
			ap_be = cu_esp_at_ipv4_to_be((const char *)esp_state.soft_ap_ip, htonl(0x0A000001u));
			mask_be = cu_esp_at_ipv4_to_be((const char *)esp_state.soft_ap_netmask, htonl(0xFFFFFF00u));
			net_host = ntohl(ap_be) & ntohl(mask_be);
			esp_state.lan.pool_start_be = htonl(net_host | 100u);
			esp_state.lan.pool_end_be = htonl(net_host | 111u);
			esp_state.flash_dirty = 1u;
			cu_esp_timed_stall(ESP_AT_OK_DELAY);
			cu_esp_txp_ok();
			return;
		}

		if(enable != 1 ||
		   !cu_esp_expect_char(&p, ',') ||
		   !cu_esp_parse_u16_dec(&p, &lease_min) ||
		   !cu_esp_expect_char(&p, ',') ||
		   !cu_esp_parse_quoted_str(&p, start_ip, (auint)sizeof(start_ip), 0) ||
		   !cu_esp_expect_char(&p, ',') ||
		   !cu_esp_parse_quoted_str(&p, end_ip, (auint)sizeof(end_ip), 0) ||
		   !cu_esp_expect_crlf(p) ||
		   lease_min < 1 || lease_min > 2880){
			cu_esp_txp_error();
			return;
		}

		start_be = cu_esp_at_ipv4_to_be((const char *)start_ip, 0u);
		end_be = cu_esp_at_ipv4_to_be((const char *)end_ip, 0u);
		ap_be = cu_esp_at_ipv4_to_be((const char *)esp_state.soft_ap_ip, htonl(0x0A000001u));
		mask_be = cu_esp_at_ipv4_to_be((const char *)esp_state.soft_ap_netmask, htonl(0xFFFFFF00u));

		if(start_be == 0u || end_be == 0u ||
		   ntohl(start_be) > ntohl(end_be) ||
		   ((ntohl(start_be) & ntohl(mask_be)) != (ntohl(ap_be) & ntohl(mask_be))) ||
		   ((ntohl(end_be) & ntohl(mask_be)) != (ntohl(ap_be) & ntohl(mask_be)))){
			cu_esp_txp_error();
			return;
		}

		esp_state.lan.pool_start_be = start_be;
		esp_state.lan.pool_end_be = end_be;
		esp_state.flash_dirty = 1u;
		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		cu_esp_txp_ok();
		return;
	}

	cu_esp_txp_error();
}

/* ------------------------------------------------------------------------- */
/* CIPSTAMAC / CIPAPMAC (support _CUR/_DEF)                                   */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipstamac(sint8 *cmd_buf){
	const char *s = (const char*)cmd_buf;
	const char *q = strchr(s, '?');
	const char *e = strchr(s, '=');

	if(q && (!e || q < e)){
		sint8 out[96];
		if(cu_esp_ap_query_station_mac(&esp_state, out, sizeof(out)) != 0){
			cu_esp_txp_error();
			return;
		}
		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		cu_esp_txp((const char *)out);
		return;
	}

	if(e){
		const sint8 *p = (const sint8*)(e + 1);
		char mac[18];

		if(!cu_esp_parse_quoted_mac(&p, mac) || !cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}

		if(cu_esp_ap_set_station_mac(&esp_state, (const sint8 *)mac) != 0){
			cu_esp_txp_error();
			return;
		}
		esp_state.flash_dirty = 1;
		cu_esp_txp_ok();
		return;
	}

	cu_esp_txp_error();
}

void cu_esp_at_cipapmac(sint8 *cmd_buf){
	const char *s = (const char*)cmd_buf;
	const char *q = strchr(s, '?');
	const char *e = strchr(s, '=');

	if(q && (!e || q < e)){
		sint8 out[96];
		if(cu_esp_ap_query_softap_mac(&esp_state, out, sizeof(out)) != 0){
			cu_esp_txp_error();
			return;
		}
		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		cu_esp_txp((const char *)out);
		return;
	}

	if(e){
		const sint8 *p = (const sint8*)(e + 1);
		char mac[18];

		if(!cu_esp_parse_quoted_mac(&p, mac) || !cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}

		if(cu_esp_ap_set_softap_mac(&esp_state, (const sint8 *)mac) != 0){
			cu_esp_txp_error();
			return;
		}
		esp_state.flash_dirty = 1;
		cu_esp_txp_ok();
		return;
	}

	cu_esp_txp_error();
}

/* ------------------------------------------------------------------------- */
/* CIPSTA / CIPAP (support _CUR/_DEF)                                         */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipsta(sint8 *cmd_buf){
	const char *s = (const char*)cmd_buf;
	const char *q = strchr(s, '?');
	const char *e = strchr(s, '=');

	if(q && (!e || q < e)){
		sint8 out[192];
		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		if(cu_esp_ap_query_station_ip(&esp_state, out, (auint)sizeof(out)) != 0){
			cu_esp_txp_error();
			return;
		}
		cu_esp_txp((char *)out);
		return;
	}

	if(e){
		const sint8 *p = (const sint8*)(e + 1);
		sint8 ip[64];
		sint8 gw[64];
		sint8 nm[64];
		gw[0] = 0;
		nm[0] = 0;
		if(!cu_esp_parse_quoted_str(&p, ip, (auint)sizeof(ip), 0)){
			cu_esp_txp_error();
			return;
		}
		p = cu_esp_skip_ws(p);
		if(*p == ','){
			p++;
			if(!cu_esp_parse_quoted_str(&p, gw, (auint)sizeof(gw), 0)){
				cu_esp_txp_error();
				return;
			}
			if(!cu_esp_expect_char(&p, ',') || !cu_esp_parse_quoted_str(&p, nm, (auint)sizeof(nm), 0)){
				cu_esp_txp_error();
				return;
			}
		}
		if(!cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}
		if(cu_esp_ap_set_station_ip(&esp_state, ip, gw, nm) != 0){
			cu_esp_txp_error();
			return;
		}
		esp_state.flash_dirty = 1;
		cu_esp_txp_ok();
		return;
	}

	cu_esp_txp_error();
}


void cu_esp_at_cipap(sint8 *cmd_buf){
	const char *s = (const char*)cmd_buf;
	const char *q = strchr(s, '?');
	const char *e = strchr(s, '=');

	if(q && (!e || q < e)){
		sint8 out[192];
		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		if(cu_esp_ap_query_softap_ip(&esp_state, out, (auint)sizeof(out)) != 0){
			cu_esp_txp_error();
			return;
		}
		cu_esp_txp((char *)out);
		return;
	}

	if(e){
		const sint8 *p = (const sint8*)(e + 1);
		sint8 ip[64];
		sint8 gw[64];
		sint8 nm[64];
		gw[0] = 0;
		nm[0] = 0;
		if(!cu_esp_parse_quoted_str(&p, ip, (auint)sizeof(ip), 0)){
			cu_esp_txp_error();
			return;
		}
		p = cu_esp_skip_ws(p);
		if(*p == ','){
			p++;
			if(!cu_esp_parse_quoted_str(&p, gw, (auint)sizeof(gw), 0)){
				cu_esp_txp_error();
				return;
			}
			if(!cu_esp_expect_char(&p, ',') || !cu_esp_parse_quoted_str(&p, nm, (auint)sizeof(nm), 0)){
				cu_esp_txp_error();
				return;
			}
		}
		if(!cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}
		if(cu_esp_ap_set_softap_ip(&esp_state, ip, gw, nm) != 0){
			cu_esp_txp_error();
			return;
		}
		esp_state.flash_dirty = 1;
		cu_esp_txp_ok();
		return;
	}

	cu_esp_txp_error();
}


/* ------------------------------------------------------------------------- */
/* CIPDNS (newer AT command)                                                  */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipdns(sint8 *cmd_buf){
	const char *s = (const char*)cmd_buf;
	const char *q = strchr(s, '?');
	const char *e = strchr(s, '=');

	if(q && (!e || q < e)){
		cu_esp_txp("+CIPDNS:");
		cu_esp_txi((sint32)esp_state.dns_enable);
		cu_esp_txp(",\"");
		cu_esp_txp(((char*)esp_state.dns_server[0]));
		cu_esp_txp("\",\"");
		cu_esp_txp(((char*)esp_state.dns_server[1]));
		cu_esp_txp("\",\"");
		cu_esp_txp(((char*)esp_state.dns_server[2]));
		cu_esp_txp("\"\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(!e){
		cu_esp_txp_error();
		return;
	}
	e++;

	{
		const sint8 *p = (const sint8*)e;
		int en = 0;
		sint8 d1[64], d2[64], d3[64];

		d1[0] = d2[0] = d3[0] = 0;

		if(!cu_esp_parse_bool01(&p, &en)){
			cu_esp_txp_error();
			return;
		}

		p = cu_esp_skip_ws(p);
		if(*p == ','){
			p++;
			if(!cu_esp_parse_quoted_str(&p, d1, (auint)sizeof(d1), 0)){
				cu_esp_txp_error();
				return;
			}

			p = cu_esp_skip_ws(p);
			if(*p == ','){
				p++;
				if(!cu_esp_parse_quoted_str(&p, d2, (auint)sizeof(d2), 0)){
					cu_esp_txp_error();
					return;
				}

				p = cu_esp_skip_ws(p);
				if(*p == ','){
					p++;
					if(!cu_esp_parse_quoted_str(&p, d3, (auint)sizeof(d3), 0)){
						cu_esp_txp_error();
						return;
					}
				}
			}
		}

		if(!cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}

		esp_state.dns_enable = (uint8)en;
		if(d1[0]) snprintf((char*)esp_state.dns_server[0], sizeof esp_state.dns_server[0], "%s", (char*)d1);
		if(d2[0]) snprintf((char*)esp_state.dns_server[1], sizeof esp_state.dns_server[1], "%s", (char*)d2);
		if(d3[0]) snprintf((char*)esp_state.dns_server[2], sizeof esp_state.dns_server[2], "%s", (char*)d3);

		cu_esp_txp_ok();
	}
}

/* ------------------------------------------------------------------------- */
/* CIPDOMAIN (newer AT command)                                               */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipdomain(sint8 *cmd_buf){
	const sint8 *e = (const sint8*)strchr((const char*)cmd_buf, '=');
	sint8 host[129];

	if(!e){
		cu_esp_txp_error();
		return;
	}
	e++;

	{
		const sint8 *p = e;
		if(!cu_esp_parse_quoted_str(&p, host, (auint)sizeof(host), 0) || !cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}
	}

	if(cu_esp_dns_async_start((const char *)host) != 0){
		cu_esp_txp_error();
		return;
	}
}

/* ------------------------------------------------------------------------- */
/* CIPSTO                                                                     */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipsto(sint8 *cmd_buf){
	const sint8 *p = (const sint8*)strchr((const char*)cmd_buf, '?');
	const sint8 *e = (const sint8*)strchr((const char*)cmd_buf, '=');

	if(p && (!e || p < e)){
		cu_esp_txp("+CIPSTO:");
		cu_esp_txi((sint32)esp_state.server_timeout);
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(e){
		int v = 0;
		e++;
		if(!cu_esp_parse_u16_dec(&e, &v) || v > 7200 || !cu_esp_expect_crlf(e)){
			cu_esp_txp_error();
			return;
		}
		esp_state.server_timeout = (uint16)v;
		cu_esp_txp_ok();
		return;
	}

	cu_esp_txp_error();
}

/* ------------------------------------------------------------------------- */
/* CIFSR (simple)                                                             */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cifsr(sint8 *cmd_buf){
	(void)cmd_buf;
	if((esp_state.wifi_mode == ESP_WIFI_MODE_STATION) || (esp_state.wifi_mode == ESP_WIFI_MODE_SOFTAP_STATION)){
		cu_esp_txp("+CIFSR:STAIP,\"");
		cu_esp_txp((char *)esp_state.station_ip);
		cu_esp_txp("\"\r\n");
		cu_esp_txp("+CIFSR:STAMAC,\"");
		cu_esp_txp((char *)esp_state.station_mac);
		cu_esp_txp("\"\r\n");
	}
	if((esp_state.wifi_mode == ESP_WIFI_MODE_SOFTAP) || (esp_state.wifi_mode == ESP_WIFI_MODE_SOFTAP_STATION)){
		cu_esp_txp("+CIFSR:APIP,\"");
		cu_esp_txp((char *)esp_state.soft_ap_ip);
		cu_esp_txp("\"\r\n");
		cu_esp_txp("+CIFSR:APMAC,\"");
		cu_esp_txp((char *)esp_state.soft_ap_mac);
		cu_esp_txp("\"\r\n");
	}
	cu_esp_txp_ok();
}


/* ------------------------------------------------------------------------- */
/* SYSMSG / SLEEP (query-only stubs)                                          */
/* ------------------------------------------------------------------------- */
void cu_esp_at_sysmsg(sint8 *cmd_buf){
	(void)cmd_buf;
	cu_esp_timed_stall(ESP_AT_OK_DELAY);
	cu_esp_txp("+SYSMSG:");
	cu_esp_txi((sint32)esp_state.sysmsg_flags);
	cu_esp_txp("\r\n");
	cu_esp_txp_ok();
}

void cu_esp_at_sleep(sint8 *cmd_buf){
	(void)cmd_buf;
	cu_esp_timed_stall(ESP_AT_OK_DELAY);
	cu_esp_txp("+SLEEP:");
	cu_esp_txi((sint32)esp_state.sleep_mode);
	cu_esp_txp("\r\n");
	cu_esp_txp_ok();
}

/* ------------------------------------------------------------------------- */
/* CIPSNTPCFG (fixed: query/clear/set)                                        */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipsntpcfg(sint8 *cmd_buf){
	const char *s = (const char*)cmd_buf;
	const char *q = strchr(s, '?');
	const char *e = strchr(s, '=');

	if(q && (!e || q < e)){
		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		cu_esp_txp("+CIPSNTPCFG:");
		cu_esp_txi((sint32)esp_state.sntp_enabled);
		cu_esp_txp(",");
		cu_esp_txi((sint32)esp_state.sntp_timezone);
		cu_esp_txp(",\"");
		cu_esp_txp((char*)esp_state.sntp_server[0]);
		cu_esp_txp("\",\"");
		cu_esp_txp((char*)esp_state.sntp_server[1]);
		cu_esp_txp("\",\"");
		cu_esp_txp((char*)esp_state.sntp_server[2]);
		cu_esp_txp("\"\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(!e){
		if(strstr(s, "\r\n") != NULL){
			esp_state.sntp_enabled = 0;
			esp_state.sntp_timezone = ESP_DEFAULT_TIMEZONE;
			snprintf((char*)esp_state.sntp_server[0], sizeof(esp_state.sntp_server[0]), "%s", default_sntp_server0);
			snprintf((char*)esp_state.sntp_server[1], sizeof(esp_state.sntp_server[1]), "%s", default_sntp_server1);
			snprintf((char*)esp_state.sntp_server[2], sizeof(esp_state.sntp_server[2]), "%s", default_sntp_server2);
			esp_state.flash_dirty = 1;
			cu_esp_timed_stall(ESP_AT_OK_DELAY);
			cu_esp_txp_ok();
			return;
		}
		cu_esp_txp_error();
		return;
	}

	{
		const sint8 *p = (const sint8*)(e + 1);
		int en = 0;
		sint32 tz = 0;
		sint8 s0[48], s1[48], s2[48];

		s0[0] = s1[0] = s2[0] = 0;

		if(!cu_esp_parse_u16_dec(&p, &en) || (en != 0 && en != 1) || !cu_esp_expect_char(&p, ',')){
			cu_esp_txp_error();
			return;
		}

		if(!cu_esp_parse_s32_dec(&p, &tz)){
			cu_esp_txp_error();
			return;
		}

		p = cu_esp_skip_ws(p);
		if(*p == ','){
			p++;
			if(!cu_esp_parse_quoted_str(&p, s0, (auint)sizeof(s0), 0)){
				cu_esp_txp_error();
				return;
			}

			p = cu_esp_skip_ws(p);
			if(*p == ','){
				p++;
				if(!cu_esp_parse_quoted_str(&p, s1, (auint)sizeof(s1), 0)){
					cu_esp_txp_error();
					return;
				}

				p = cu_esp_skip_ws(p);
				if(*p == ','){
					p++;
					if(!cu_esp_parse_quoted_str(&p, s2, (auint)sizeof(s2), 0)){
						cu_esp_txp_error();
						return;
					}
				}
			}
		}

		if(!cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}

		if(tz < -11 || tz > 13){
			cu_esp_txp_error();
			return;
		}

		esp_state.sntp_enabled = (uint32)en;
		esp_state.sntp_timezone = (sint32)tz;

		if(s0[0]) snprintf((char*)esp_state.sntp_server[0], sizeof(esp_state.sntp_server[0]), "%s", (char*)s0);
		if(s1[0]) snprintf((char*)esp_state.sntp_server[1], sizeof(esp_state.sntp_server[1]), "%s", (char*)s1);
		if(s2[0]) snprintf((char*)esp_state.sntp_server[2], sizeof(esp_state.sntp_server[2]), "%s", (char*)s2);

		esp_state.flash_dirty = 1;
		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		cu_esp_txp_ok();
	}
}

/* ------------------------------------------------------------------------- */
/* CIPSNTPTIME                                                                */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipsntptime(sint8 *cmd_buf){
	(void)cmd_buf;

	time_t current_time;
	time(&current_time);
	struct tm *curr_t_struct = gmtime(&current_time);

	cu_esp_timed_stall(ESP_SNTP_NET_DELAY);
	snprintf((char *)esp_state.sntp_lasttime[0], sizeof(esp_state.sntp_lasttime[0]), "%s", asctime(curr_t_struct));
	cu_esp_txp((char *)esp_state.sntp_lasttime[0]);
}

/* ------------------------------------------------------------------------- */
/* MDNS (newer AT command)                                                    */
/* ------------------------------------------------------------------------- */
void cu_esp_at_mdns(sint8 *cmd_buf){
	const char *s = (const char*)cmd_buf;
	const char *q = strchr(s, '?');
	const char *e = strchr(s, '=');

	if(q && (!e || q < e)){
		cu_esp_txp("+MDNS:");
		cu_esp_txi((sint32)esp_state.mdns_enable);
		cu_esp_txp(",\"");
		cu_esp_txp(((char*)esp_state.mdns_host));
		cu_esp_txp("\",\"");
		cu_esp_txp(((char*)esp_state.mdns_service));
		cu_esp_txp("\",");
		cu_esp_txi((sint32)esp_state.mdns_port);
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(!e){
		cu_esp_txp_error();
		return;
	}
	e++;

	{
		const sint8 *p = (const sint8*)e;
		int en = 0;
		int port = 0;
		sint8 h[64], svc[64];

		h[0] = svc[0] = 0;

		if(!cu_esp_parse_bool01(&p, &en)){
			cu_esp_txp_error();
			return;
		}

		p = cu_esp_skip_ws(p);
		if(*p == ','){
			p++;
			if(!cu_esp_parse_quoted_str(&p, h, (auint)sizeof(h), 0) ||
			   !cu_esp_expect_char(&p, ',') ||
			   !cu_esp_parse_quoted_str(&p, svc, (auint)sizeof(svc), 0) ||
			   !cu_esp_expect_char(&p, ',') ||
			   !cu_esp_parse_u16_dec(&p, &port)){
				cu_esp_txp_error();
				return;
			}
		}

		if(!cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}

		esp_state.mdns_enable = (uint8)en;
		if(h[0]) snprintf((char*)esp_state.mdns_host, sizeof esp_state.mdns_host, "%s", (char*)h);
		if(svc[0]) snprintf((char*)esp_state.mdns_service, sizeof esp_state.mdns_service, "%s", (char*)svc);
		if(port > 0 && port <= 65535) esp_state.mdns_port = (uint16)port;

		cu_esp_txp_ok();
	}
}

/* ------------------------------------------------------------------------- */
/* SYSADC / SYSRAM / CWLAPOPT / CWHOSTNAME stubs                              */
/* ------------------------------------------------------------------------- */
void cu_esp_at_sysadc(sint8 *cmd_buf){ (void)cmd_buf; }
void cu_esp_at_sysram(sint8 *cmd_buf){
	(void)cmd_buf;
	cu_esp_txp("+SYSRAM:148408,84044\r\n");
	cu_esp_txp_ok();
}
void cu_esp_at_cwhostname(sint8 *cmd_buf){
	(void)cmd_buf;
	cu_esp_txp_ok();
}

/* ------------------------------------------------------------------------- */
/* WPS                                                                        */
/* ------------------------------------------------------------------------- */
void cu_esp_at_wps(sint8 *cmd_buf){
	const sint8 *e = (const sint8*)strchr((const char*)cmd_buf, '=');
	int v = 0;

	if(!e){
		cu_esp_txp_error();
		return;
	}
	e++;

	if(!cu_esp_parse_u16_dec(&e, &v) || (v != 0 && v != 1) || !cu_esp_expect_crlf(e)){
		cu_esp_txp_error();
		return;
	}

	if(esp_state.wifi_mode != ESP_WIFI_MODE_STATION){
		cu_esp_txp_error();
		return;
	}

	esp_state.wps = (uint8)v;
	cu_esp_txp_ok();
}

void cu_esp_at_wakeupgpio(sint8 *cmd_buf){ (void)cmd_buf; }

/* ------------------------------------------------------------------------- */
/* GPIO SYS*                                                                  */
/* ------------------------------------------------------------------------- */
void cu_esp_at_sysgpioread(sint8 *cmd_buf){
	const sint8 *p = (const sint8*)strchr((const char*)cmd_buf, '=');
	int pin = 0;

	if(!p){
		cu_esp_txp_error();
		return;
	}
	p++;

	if(!cu_esp_parse_u16_dec(&p, &pin) || !cu_esp_expect_crlf(p) || pin < 0 || pin >= ESP_GPIO_PIN_COUNT){
		cu_esp_txp_error();
		return;
	}

	if(esp_state.gpio_mode[pin] != 3){
		cu_esp_txp("NOT GPIO MODE!\r\n");
		cu_esp_txp_error();
		return;
	}

	cu_esp_txp("+SYSGPIOREAD:");
	cu_esp_txi(pin);
	cu_esp_txp(",");
	cu_esp_txi((sint32)esp_state.gpio_dir[pin]);
	cu_esp_txp(",");
	cu_esp_txi((sint32)esp_state.gpio_level[pin]);
	cu_esp_txp("\r\n\r\n");
	cu_esp_txp_ok();
}

void cu_esp_at_sysgpiowrite(sint8 *cmd_buf){
	const sint8 *p = (const sint8*)strchr((const char*)cmd_buf, '=');
	int pin = 0;
	int val = 0;

	if(!p){
		cu_esp_txp_error();
		return;
	}
	p++;

	if(!cu_esp_parse_u16_dec(&p, &pin) ||
	   !cu_esp_expect_char(&p, ',') ||
	   !cu_esp_parse_bool01(&p, &val) ||
	   !cu_esp_expect_crlf(p) ||
	   pin < 0 || pin >= ESP_GPIO_PIN_COUNT){
		cu_esp_txp_error();
		return;
	}

	if(esp_state.gpio_mode[pin] != 3 || esp_state.gpio_dir[pin] != 1){
		cu_esp_txp_error();
		return;
	}

	esp_state.gpio_level[pin] = (uint8)val;
	cu_esp_txp_ok();
}

void cu_esp_at_sysgpiodir(sint8 *cmd_buf){
	const sint8 *p = (const sint8*)strchr((const char*)cmd_buf, '=');
	int pin = 0;
	int dir = 0;

	if(!p){
		cu_esp_txp_error();
		return;
	}
	p++;

	if(!cu_esp_parse_u16_dec(&p, &pin) ||
	   !cu_esp_expect_char(&p, ',') ||
	   !cu_esp_parse_bool01(&p, &dir) ||
	   !cu_esp_expect_crlf(p) ||
	   pin < 0 || pin >= ESP_GPIO_PIN_COUNT){
		cu_esp_txp_error();
		return;
	}

	if(esp_state.gpio_mode[pin] != 3){
		cu_esp_txp("NOT GPIO MODE!\r\n");
		cu_esp_txp_error();
		return;
	}

	esp_state.gpio_dir[pin] = (uint8)dir;
	cu_esp_txp_ok();
}

void cu_esp_at_sysiogetcfg(sint8 *cmd_buf){
	const sint8 *p = (const sint8*)strchr((const char*)cmd_buf, '=');
	int pin = 0;

	if(!p){
		cu_esp_txp_error();
		return;
	}
	p++;

	if(!cu_esp_parse_u16_dec(&p, &pin) || !cu_esp_expect_crlf(p) || pin < 0 || pin >= ESP_GPIO_PIN_COUNT){
		cu_esp_txp_error();
		return;
	}

	cu_esp_txp("+SYSIOGETCFG:");
	cu_esp_txi(pin);
	cu_esp_txp(",");
	cu_esp_txi((sint32)esp_state.gpio_mode[pin]);
	cu_esp_txp(",");
	cu_esp_txi((sint32)esp_state.gpio_pullup[pin]);
	cu_esp_txp("\r\n\r\n");
	cu_esp_txp_ok();
}

void cu_esp_at_sysiosetcfg(sint8 *cmd_buf){
	const sint8 *p = (const sint8*)strchr((const char*)cmd_buf, '=');
	int pin = 0;
	int mode = 0;
	int pull = 0;

	if(!p){
		cu_esp_txp_error();
		return;
	}
	p++;

	if(!cu_esp_parse_u16_dec(&p, &pin) ||
	   !cu_esp_expect_char(&p, ',') ||
	   !cu_esp_parse_u16_dec(&p, &mode) ||
	   !cu_esp_expect_char(&p, ',') ||
	   !cu_esp_parse_u16_dec(&p, &pull) ||
	   !cu_esp_expect_crlf(p) ||
	   pin < 0 || pin >= ESP_GPIO_PIN_COUNT ||
	   mode < 0 || mode > 3 ||
	   pull < 0 || pull > 1){
		cu_esp_txp_error();
		return;
	}

	esp_state.gpio_mode[pin] = (uint8)mode;
	esp_state.gpio_pullup[pin] = (uint8)pull;
	if(mode == 3)
		esp_state.gpio_dir[pin] = 0;

	cu_esp_txp_ok();
}

/* ------------------------------------------------------------------------- */
/* CIPBUFRECVMODE / CIPBUFRECVLEN / CIPBUFRECVDATA                            */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipbufrecvmode(sint8 *cmd_buf){
	cu_state_esp_t *es = cu_esp_get_state();
	const char *s = (const char*)cmd_buf;
	const char *q = strchr(s, '?');
	const char *e = strchr(s, '=');

	if(q && (!e || q < e)){
		cu_esp_txp("+CIPBUFRECVMODE:");
		cu_esp_txi((sint32)es->cipbuf_recv_mode);
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(e){
		const sint8 *p = (const sint8*)(e + 1);
		int mode = 0;
		if(!cu_esp_parse_bool01(&p, &mode) || !cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}
		es->cipbuf_recv_mode = (uint8)mode;
		cu_esp_cipbuf_clear_all(es);
		cu_esp_txp_ok();
		return;
	}

	cu_esp_txp_error();
}

void cu_esp_at_cipbufrecvlen(sint8 *cmd_buf){
	cu_state_esp_t *es = cu_esp_get_state();
	const char *s = (const char*)cmd_buf;
	const char *q = strchr(s, '?');
	const char *e = strchr(s, '=');

	if(q && (!e || q < e)){
		if(es->state & ESP_MUX){
			for(uint8 i = 0; i < ESP_CIPBUF_MAX_LINKS; i++){
				uint16 n = cu_esp_cipbuf_avail(es, i);
				if(!n) continue;
				cu_esp_txp("+CIPBUFRECVLEN:");
				cu_esp_txi((sint32)i);
				cu_esp_txp(",");
				cu_esp_txi((sint32)n);
				cu_esp_txp("\r\n");
			}
			cu_esp_txp_ok();
			return;
		}else{
			uint16 n = cu_esp_cipbuf_avail(es, 0);
			cu_esp_txp("+CIPBUFRECVLEN:");
			cu_esp_txi((sint32)n);
			cu_esp_txp("\r\n");
			cu_esp_txp_ok();
			return;
		}
	}

	if((es->state & ESP_MUX) && e){
		const sint8 *p = (const sint8*)(e + 1);
		auint id = 0;
		if(!cu_esp_parse_u32_8(p, &id, &p) || !cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}
		if(id >= ESP_CIPBUF_MAX_LINKS){
			cu_esp_txp_error();
			return;
		}
		cu_esp_txp("+CIPBUFRECVLEN:");
		cu_esp_txi((sint32)id);
		cu_esp_txp(",");
		cu_esp_txi((sint32)cu_esp_cipbuf_avail(es, (uint8)id));
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();
		return;
	}

	cu_esp_txp_error();
}

void cu_esp_at_cipbufrecvdata(sint8 *cmd_buf){
	cu_state_esp_t *es = cu_esp_get_state();
	const sint8 *s = (const sint8*)cmd_buf;
	const sint8 *e = (const sint8*)strchr((const char*)s, '=');

	if(!es->cipbuf_recv_mode){
		cu_esp_txp_error();
		return;
	}
	if(!e){
		cu_esp_txp_error();
		return;
	}
	e++;

	if(es->state & ESP_MUX){
		const sint8 *p = e;
		auint id = 0, req = 0;
		uint16 avail, take;
		uint8 tmp[256];

		if(!cu_esp_parse_u32_8(p, &id, &p) || !cu_esp_expect_char(&p, ',')){
			cu_esp_txp_error();
			return;
		}
		if(!cu_esp_parse_u32_8(p, &req, &p) || !cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}

		if(id >= ESP_CIPBUF_MAX_LINKS || req == 0u){
			cu_esp_txp_error();
			return;
		}

		avail = cu_esp_cipbuf_avail(es, (uint8)id);
		take = (uint16)req;
		if(take > avail) take = avail;
		if(take > (uint16)sizeof(tmp)) take = (uint16)sizeof(tmp);

		take = cu_esp_cipbuf_pop(es, (uint8)id, tmp, take);

		cu_esp_txp("+CIPBUFRECVDATA,");
		cu_esp_txi((sint32)id);
		cu_esp_txp(",");
		cu_esp_txi((sint32)take);
		cu_esp_txp(":");
		if(take)
			cu_esp_txl((const char*)tmp, (auint)take);
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();
		return;
	}else{
		const sint8 *p = e;
		auint req = 0;
		uint16 avail, take;
		uint8 tmp[256];

		if(!cu_esp_parse_u32_8(p, &req, &p) || !cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}

		if(req == 0u){
			cu_esp_txp_error();
			return;
		}

		avail = cu_esp_cipbuf_avail(es, 0);
		take = (uint16)req;
		if(take > avail) take = avail;
		if(take > (uint16)sizeof(tmp)) take = (uint16)sizeof(tmp);

		take = cu_esp_cipbuf_pop(es, 0, tmp, take);

		cu_esp_txp("+CIPBUFRECVDATA,");
		cu_esp_txi((sint32)take);
		cu_esp_txp(":");
		if(take)
			cu_esp_txl((const char*)tmp, (auint)take);
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();
		return;
	}
}

/* ------------------------------------------------------------------------- */
/* CIPRECV* aliases (newer naming)                                            */
/* ------------------------------------------------------------------------- */
void cu_esp_at_ciprecvmode(sint8 *cmd_buf){
	/* Alias newer command to existing buffered receive mode */
	cu_esp_at_cipbufrecvmode(cmd_buf);
}

void cu_esp_at_ciprecvlen(sint8 *cmd_buf){
	/* Alias newer command to existing buffered receive len */
	cu_esp_at_cipbufrecvlen(cmd_buf);
}

void cu_esp_at_ciprecvdata(sint8 *cmd_buf){
	/* Alias newer command to existing buffered receive data */
	cu_esp_at_cipbufrecvdata(cmd_buf);
}

/* ------------------------------------------------------------------------- */
/* SSL config commands (newer AT command stubs + stored values)               */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipsslconf(sint8 *cmd_buf){
	cu_esp_at_cipsslcconf(cmd_buf);
}

void cu_esp_at_cipsslsize(sint8 *cmd_buf){
	const char *s = (const char*)cmd_buf;
	const char *q = strchr(s, '?');
	const char *e = strchr(s, '=');
	if(q && (!e || q < e)){
		cu_esp_txp("+CIPSSLSIZE:");
		cu_esp_txi((sint32)esp_state.ssl_rx_buf_size);
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();
		return;
	}
	if(!e){
		cu_esp_txp_error();
		return;
	}
	e++;
	{
		const sint8 *p = (const sint8*)e;
		int v = 0;
		if(!cu_esp_parse_u16_dec(&p, &v) || !cu_esp_expect_crlf(p) || v < 2048 || v > 16384){
			cu_esp_txp_error();
			return;
		}
		esp_state.ssl_rx_buf_size = (uint16)v;
		cu_esp_txp_ok();
	}
}

void cu_esp_at_cipsslcconf(sint8 *cmd_buf){
	const char *s = (const char*)cmd_buf;
	const char *q = strchr(s, '?');
	const char *e = strchr(s, '=');
	uint8 link = 0;

	if(q && (!e || q < e)){
		cu_esp_txp("+CIPSSLCCONF:");
		cu_esp_txi((sint32)esp_state.ssl_auth_mode[0]);
		cu_esp_txp(",");
		cu_esp_txi((sint32)esp_state.ssl_pki_num[0]);
		cu_esp_txp(",");
		cu_esp_txi((sint32)esp_state.ssl_ca_num[0]);
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(!e){
		cu_esp_txp_error();
		return;
	}
	e++;

	{
		const sint8 *p = (const sint8*)e;
		auint a = 0, b = 0, c = 0;

		if(!cu_esp_parse_optional_link_prefix(&p, &link)){
			cu_esp_txp_error();
			return;
		}
		if(!cu_esp_parse_u32_8(p, &a, &p) || !cu_esp_expect_char(&p, ',') ||
		   !cu_esp_parse_u32_8(p, &b, &p) || !cu_esp_expect_char(&p, ',') ||
		   !cu_esp_parse_u32_8(p, &c, &p) || !cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}

		if(a > 3u || b > 255u || c > 255u){
			cu_esp_txp_error();
			return;
		}

		esp_state.ssl_auth_mode[link] = (uint8)a;
		esp_state.ssl_pki_num[link] = (uint8)b;
		esp_state.ssl_ca_num[link] = (uint8)c;
		cu_esp_txp_ok();
	}
}

void cu_esp_at_cipsslcsni(sint8 *cmd_buf){
	const char *s = (const char*)cmd_buf;
	const char *q = strchr(s, '?');
	const char *e = strchr(s, '=');
	uint8 link = 0;

	if(q && (!e || q < e)){
		cu_esp_txp("+CIPSSLCSNI:\"");
		cu_esp_txp((const char *)esp_state.ssl_sni[0]);
		cu_esp_txp("\"\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(!e){
		cu_esp_txp_error();
		return;
	}
	e++;

	{
		const sint8 *p = (const sint8*)e;
		sint8 sni[96];

		if(!cu_esp_parse_optional_link_prefix(&p, &link)){
			cu_esp_txp_error();
			return;
		}
		if(!cu_esp_parse_quoted_str(&p, sni, (auint)sizeof(sni), 0) || !cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}
		snprintf((char *)esp_state.ssl_sni[link], sizeof(esp_state.ssl_sni[link]), "%s", (char*)sni);
		cu_esp_txp_ok();
	}
}

void cu_esp_at_cipsslccn(sint8 *cmd_buf){
	const char *s = (const char*)cmd_buf;
	const char *q = strchr(s, '?');
	const char *e = strchr(s, '=');
	uint8 link = 0;

	if(q && (!e || q < e)){
		cu_esp_txp("+CIPSSLCCN:\"");
		cu_esp_txp((const char *)esp_state.ssl_common_name[0]);
		cu_esp_txp("\"\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(!e){
		cu_esp_txp_error();
		return;
	}
	e++;

	{
		const sint8 *p = (const sint8*)e;
		sint8 cn[96];

		if(!cu_esp_parse_optional_link_prefix(&p, &link)){
			cu_esp_txp_error();
			return;
		}
		if(!cu_esp_parse_quoted_str(&p, cn, (auint)sizeof(cn), 0) || !cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}
		snprintf((char *)esp_state.ssl_common_name[link], sizeof(esp_state.ssl_common_name[link]), "%s", (const char *)cn);
		cu_esp_txp_ok();
	}
}

void cu_esp_at_cipsslcalpn(sint8 *cmd_buf){
	const char *s = (const char*)cmd_buf;
	const char *q = strchr(s, '?');
	const char *e = strchr(s, '=');
	uint8 link = 0;

	if(q && (!e || q < e)){
		cu_esp_txp("+CIPSSLCALPN:");
		cu_esp_txi((sint32)esp_state.ssl_alpn_count[0]);
		if(esp_state.ssl_alpn_count[0] > 0){
			cu_esp_txp(",\"");
			cu_esp_txp((const char *)esp_state.ssl_alpn0[0]);
			cu_esp_txp("\"");
		}
		if(esp_state.ssl_alpn_count[0] > 1){
			cu_esp_txp(",\"");
			cu_esp_txp((const char *)esp_state.ssl_alpn1[0]);
			cu_esp_txp("\"");
		}
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(!e){
		cu_esp_txp_error();
		return;
	}
	e++;

	{
		const sint8 *p = (const sint8*)e;
		auint cnt = 0;
		sint8 a0[32], a1[32];

		a0[0] = a1[0] = 0;

		if(!cu_esp_parse_optional_link_prefix(&p, &link)){
			cu_esp_txp_error();
			return;
		}
		if(!cu_esp_parse_u32_8(p, &cnt, &p) || cnt > 2u){
			cu_esp_txp_error();
			return;
		}

		if(cnt >= 1u){
			if(!cu_esp_expect_char(&p, ',') || !cu_esp_parse_quoted_str(&p, a0, (auint)sizeof(a0), 0)){
				cu_esp_txp_error();
				return;
			}
		}
		if(cnt >= 2u){
			if(!cu_esp_expect_char(&p, ',') || !cu_esp_parse_quoted_str(&p, a1, (auint)sizeof(a1), 0)){
				cu_esp_txp_error();
				return;
			}
		}
		if(!cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}

		esp_state.ssl_alpn_count[link] = (uint8)cnt;
		esp_state.ssl_alpn0[link][0] = 0;
		esp_state.ssl_alpn1[link][0] = 0;
		if(cnt >= 1u) snprintf((char *)esp_state.ssl_alpn0[link], sizeof(esp_state.ssl_alpn0[link]), "%s", (const char *)a0);
		if(cnt >= 2u) snprintf((char *)esp_state.ssl_alpn1[link], sizeof(esp_state.ssl_alpn1[link]), "%s", (const char *)a1);

		cu_esp_txp_ok();
	}
}

void cu_esp_at_cipsslcpsk(sint8 *cmd_buf){
	const char *s = (const char*)cmd_buf;
	const char *q = strchr(s, '?');
	const char *e = strchr(s, '=');
	uint8 link = 0;

	if(q && (!e || q < e)){
		cu_esp_txp("+CIPSSLCPSK:\"");
		cu_esp_txp((const char *)esp_state.ssl_psk_id[0]);
		cu_esp_txp("\",\"");
		cu_esp_txp((const char *)esp_state.ssl_psk_key[0]);
		cu_esp_txp("\"\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(!e){
		cu_esp_txp_error();
		return;
	}
	e++;

	{
		const sint8 *p = (const sint8*)e;
		sint8 id[64], key[64];

		if(!cu_esp_parse_optional_link_prefix(&p, &link)){
			cu_esp_txp_error();
			return;
		}

		if(!cu_esp_parse_quoted_str(&p, id, (auint)sizeof(id), 0) ||
		   !cu_esp_expect_char(&p, ',') ||
		   !cu_esp_parse_quoted_str(&p, key, (auint)sizeof(key), 0) ||
		   !cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}

		snprintf((char *)esp_state.ssl_psk_id[link], sizeof(esp_state.ssl_psk_id[link]), "%s", (const char *)id);
		snprintf((char *)esp_state.ssl_psk_key[link], sizeof(esp_state.ssl_psk_key[link]), "%s", (const char *)key);
		cu_esp_txp_ok();
	}
}

/* ------------------------------------------------------------------------- */
/* RFPOWER (rewritten concise)                                                */
/* ------------------------------------------------------------------------- */
void cu_esp_at_rfpower(sint8 *cmd_buf){
	const char *s = (const char*)cmd_buf;
	const char *q = strchr(s, '?');
	const char *e = strchr(s, '=');

	if(q && (!e || q < e)){
		cu_esp_txp("+RFPOWER:");
		cu_esp_txi((sint32)esp_state.rf_power);
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(e){
		auint v = (auint)atoi(e + 1);
		if(v > 82u){
			cu_esp_txp_error();
			return;
		}
		esp_state.rf_power = (uint8)v;
		cu_esp_txp_ok();
		return;
	}

	cu_esp_txp_error();
}

/* ------------------------------------------------------------------------- */
/* RFVDD                                                                      */
/* ------------------------------------------------------------------------- */
void cu_esp_at_rfvdd(sint8 *cmd_buf){
	const char *s = (const char *)cmd_buf;
	const char *eq;

	if(strchr(s, '?') != NULL){
		cu_esp_txp_error();
		return;
	}

	eq = strchr(s, '=');
	if(eq != NULL){
		sint32 vdd = (sint32)cu_esp_atoi((char *)(eq + 1));
		if(vdd < 1900 || vdd > 3300){
			cu_esp_txp_error();
			return;
		}
		esp_state.vdd33 = (uint16)vdd;
		cu_esp_txp_ok();
		return;
	}

	{
		uint16 vdd = esp_state.vdd33 ? esp_state.vdd33 : 3300;
		cu_esp_txp("+RFVDD:");
		cu_esp_txi((sint32)vdd);
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();
	}
}

/* ------------------------------------------------------------------------- */
/* RESTORE                                                                    */
/* ------------------------------------------------------------------------- */
void cu_esp_at_restore(sint8 *cmd_buf){
	(void)cmd_buf;
	cu_esp_reset_factory();
	cu_esp_save_config();
	cu_esp_txp_ok();
	cu_esp_at_rst();
}

/* ------------------------------------------------------------------------- */
/* CIPDINFO                                                                   */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipdinfo(sint8 *cmd_buf){
	const sint8 *e = (const sint8*)strchr((const char*)cmd_buf, '=');
	int v = 0;

	if(!e){
		cu_esp_txp_error();
		return;
	}
	e++;

	if(!cu_esp_parse_bool01(&e, &v) || !cu_esp_expect_crlf(e)){
		cu_esp_txp_error();
		return;
	}

	if(v == 0)
		esp_state.state &= ~ESP_CIPDINFO;
	else
		esp_state.state |= ESP_CIPDINFO;

	cu_esp_txp_ok();
}

/* ------------------------------------------------------------------------- */
/* PING                                                                       */
/* ------------------------------------------------------------------------- */
void cu_esp_at_ping(sint8 *cmd_buf){
	sint8 *p = cmd_buf + 8; /* "AT+PING=" */
	char host[256];
	sint16 timeout_ms = 5000;
	int i = 0;

	while(*p == ' ')
		p++;

	if(*p != '"'){
		cu_esp_txp_error();
		return;
	}
	p++;

	while(*p && *p != '"' && i < (int)(sizeof(host) - 1))
		host[i++] = *p++;
	host[i] = '\0';

	if(*p != '"' || i == 0){
		cu_esp_txp_error();
		return;
	}
	p++;

	while(*p == ' ')
		p++;

	if(*p == ','){
		sint32 t = 0;
		p++;
		while(*p == ' ')
			p++;
		if(*p < '0' || *p > '9'){
			cu_esp_txp_error();
			return;
		}
		while(*p >= '0' && *p <= '9'){
			t = t * 10 + (*p - '0');
			if(t > 65535){
				t = 65535;
				break;
			}
			p++;
		}
		timeout_ms = (sint16)t;
	}

	if(!cu_esp_expect_crlf(p)){
		cu_esp_txp_error();
		return;
	}

	if(cu_esp_ping_async_start(host, timeout_ms) != 0){
		cu_esp_txp_error();
		return;
	}
}

/* ------------------------------------------------------------------------- */
/* CWAUTOCONN                                                                 */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cwautoconn(sint8 *cmd_buf){
	const sint8 *e = (const sint8*)strchr((const char*)cmd_buf, '=');
	int v = 0;

	if(!e){
		cu_esp_txp_error();
		return;
	}
	e++;

	if(!cu_esp_parse_bool01(&e, &v) || !cu_esp_expect_crlf(e)){
		cu_esp_txp_error();
		return;
	}

	if(v == 0)
		esp_state.state &= ~ESP_AUTOCONNECT;
	else
		esp_state.state |= ESP_AUTOCONNECT;

	cu_esp_txp_ok();
}

/* ------------------------------------------------------------------------- */
/* CWSTARTSMART / CWSTOPSMART                                                 */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cwstartsmart(sint8 *cmd_buf){
	(void)cmd_buf;
	esp_state.state |= ESP_SMARTCONFIG_ACTIVE;
	cu_esp_txp_ok();
}

void cu_esp_at_cwstopsmart(sint8 *cmd_buf){
	(void)cmd_buf;
	esp_state.state &= ~ESP_SMARTCONFIG_ACTIVE;
	cu_esp_txp_ok();
}

/* ------------------------------------------------------------------------- */
/* CIUPDATE (stub)                                                            */
/* ------------------------------------------------------------------------- */
void cu_esp_at_ciupdate(sint8 *cmd_buf){
	(void)cmd_buf;

	cu_esp_timed_stall(ESP_UZEBOX_CORE_FREQUENCY / 4);
	cu_esp_txp("1: found server\n");
	cu_esp_timed_stall(ESP_UZEBOX_CORE_FREQUENCY / 10);
	cu_esp_txp("2: connect server\n");
	cu_esp_timed_stall(ESP_UZEBOX_CORE_FREQUENCY / 8);
	cu_esp_txp("3: got edition\n");
	cu_esp_timed_stall(ESP_UZEBOX_CORE_FREQUENCY / 10);
	cu_esp_txp("4: start update\n");
	cu_esp_timed_stall(ESP_UZEBOX_CORE_FREQUENCY * 5);
	cu_esp_at_rst();
}

/* ------------------------------------------------------------------------- */
/* RST                                                                        */
/* ------------------------------------------------------------------------- */
void cu_esp_at_rst(void){
	esp_state.state &= ~ESP_DID_FIRST_TICK;
	esp_state.wifi_timer = 1;

	esp_state.wifi_pci_en = 0;
	esp_state.wifi_reconn_interval = ESP_DEFAULT_RECONN_INTERVAL;
	esp_state.wifi_listen_interval = ESP_DEFAULT_LISTEN_INTERVAL;
	esp_state.wifi_scan_mode = ESP_DEFAULT_SCAN_MODE;
	esp_state.wifi_jap_timeout = ESP_DEFAULT_JAP_TIMEOUT;
	esp_state.wifi_pmf = ESP_DEFAULT_PMF;

	esp_state.country_policy = ESP_DEFAULT_COUNTRY_POLICY;
	esp_state.country_start_ch = ESP_DEFAULT_COUNTRY_START_CH;
	esp_state.country_count = ESP_DEFAULT_COUNTRY_COUNT;

	esp_state.cipbuf_recv_mode = 0;
	cu_esp_cipbuf_clear_all(&esp_state);

	esp_state.state &= ~ESP_MUX;
	memset(esp_state.link_is_ssl, 0, sizeof(esp_state.link_is_ssl));
	memset(esp_state.ssl_auth_mode, 0, sizeof(esp_state.ssl_auth_mode));
	memset(esp_state.ssl_pki_num, 0, sizeof(esp_state.ssl_pki_num));
	memset(esp_state.ssl_ca_num, 0, sizeof(esp_state.ssl_ca_num));
	memset(esp_state.ssl_sni, 0, sizeof(esp_state.ssl_sni));
	memset(esp_state.ssl_common_name, 0, sizeof(esp_state.ssl_common_name));
	memset(esp_state.ssl_alpn_count, 0, sizeof(esp_state.ssl_alpn_count));
	memset(esp_state.ssl_alpn0, 0, sizeof(esp_state.ssl_alpn0));
	memset(esp_state.ssl_alpn1, 0, sizeof(esp_state.ssl_alpn1));
	memset(esp_state.ssl_psk_id, 0, sizeof(esp_state.ssl_psk_id));
	memset(esp_state.ssl_psk_key, 0, sizeof(esp_state.ssl_psk_key));
	memset(esp_state.ssl_ca_path, 0, sizeof(esp_state.ssl_ca_path));
	memset(esp_state.ssl_pki_cert_path, 0, sizeof(esp_state.ssl_pki_cert_path));
	memset(esp_state.ssl_pki_key_path, 0, sizeof(esp_state.ssl_pki_key_path));
	esp_state.server_max_conn = ESP_MAX_LINKS;

	if(esp_state.listen_socket != ESP_INVALID_SOCKET){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
		closesocket(esp_state.listen_socket);
#else
		close(esp_state.listen_socket);
#endif
		esp_state.listen_socket = ESP_INVALID_SOCKET;
	}

	for(uint32 i = 0; i < 4; i++){
		cu_esp_close_socket(i);
		cu_esp_cipbuf_clear_link(&esp_state, (uint8)i);
		esp_state.link_is_ssl[i] = 0;
	}

	cu_esp_lan_on_cwmode_change(&esp_state);
	cu_esp_txp_ok();
}

/* ------------------------------------------------------------------------- */
/* GMR                                                                        */
/* ------------------------------------------------------------------------- */
void cu_esp_at_gmr(void){
	cu_esp_txp(at_gmr_string);
}

/* ------------------------------------------------------------------------- */
/* Baud helpers                                                               */
/* ------------------------------------------------------------------------- */
static auint cu_esp_set_baud_rate(auint baud){
	if(!baud)
		return 1;

	auint denom = baud * 8u;
	auint ubrr;

	if(denom < baud)
		return 1;

	ubrr = ((ESP_UZEBOX_CORE_FREQUENCY + (baud * 4u)) / denom);
	if(!ubrr)
		return 1;
	ubrr -= 1u;

	if(ubrr > 0x0FFFu)
		return 1;

	esp_state.baud_rate = baud;
	esp_state.baud_divisor = ubrr;
	esp_state.uart_baud_bits_module_default = ubrr;
	esp_state.uart_baud_bits_module = ubrr;
	return 0;
}

void cu_esp_at_ciobaud(sint8 *cmd_buf){
	const char *s = (const char*)cmd_buf;
	const char *e = strchr(s, '=');
	auint baud;

	if(!e){
		cu_esp_txp_error();
		return;
	}

	baud = (auint)atoi(e + 1);

	cu_esp_timed_stall(ESP_AT_OK_DELAY);
	if(cu_esp_set_baud_rate(baud))
		cu_esp_txp_error();
	else
		cu_esp_txp_ok();
}

/* ------------------------------------------------------------------------- */
/* UART / UART_CUR / UART_DEF (fixed)                                         */
/* ------------------------------------------------------------------------- */
static void cu_esp_uart_emit(void){
	cu_esp_txp("+UART_CUR:");
	cu_esp_txi((sint32)esp_state.baud_rate);
	cu_esp_txp(",8,1,0,0\r\n");
	cu_esp_txp_ok();
}

void cu_esp_at_uart(sint8 *cmd_buf){
	const char *s = (const char*)cmd_buf;
	const char *q = strchr(s, '?');
	const char *e = strchr(s, '=');

	if(q && (!e || q < e)){
		cu_esp_uart_emit();
		return;
	}

	if(e){
		const sint8 *p = (const sint8*)(e + 1);
		auint baud = 0;
		int db = 0, sb = 0, par = 0, flow = 0;

		if(!cu_esp_parse_u32_8(p, &baud, &p)){
			cu_esp_txp_error();
			return;
		}
		if(!cu_esp_expect_char(&p, ',') || !cu_esp_parse_u16_dec(&p, &db) ||
		   !cu_esp_expect_char(&p, ',') || !cu_esp_parse_u16_dec(&p, &sb) ||
		   !cu_esp_expect_char(&p, ',') || !cu_esp_parse_u16_dec(&p, &par) ||
		   !cu_esp_expect_char(&p, ',') || !cu_esp_parse_u16_dec(&p, &flow) ||
		   !cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}

		if(db != 8 || sb != 1 || par != 0){
			cu_esp_txp_error();
			return;
		}

		if(cu_esp_set_baud_rate(baud)){
			cu_esp_txp_error();
			return;
		}

		esp_state.flash_dirty = 1;
		cu_esp_txp_ok();
		return;
	}

	cu_esp_txp_error();
}

void cu_esp_at_uart_cur(sint8 *cmd_buf){ cu_esp_at_uart(cmd_buf); }
void cu_esp_at_uart_def(sint8 *cmd_buf){ cu_esp_at_uart(cmd_buf); }

/* ------------------------------------------------------------------------- */
/* +IPD header + cu_esp_process_ipd()                                         */
/* ------------------------------------------------------------------------- */
static void cu_esp_tx_ipd_hdr(cu_state_esp_t *es, uint8 link, uint16 len, uint8 with_colon){
	cu_esp_txp("+IPD,");
	if(es->state & ESP_MUX){
		cu_esp_txi((sint32)link);
		cu_esp_txp(",");
	}
	cu_esp_txi((sint32)len);

	if(es->state & ESP_CIPDINFO){
		const char *rip = inet_ntoa(es->sock_info[link].sin_addr);
		uint16 rport = (uint16)ntohs(es->sock_info[link].sin_port);

		cu_esp_txp(",\"");
		cu_esp_txp(rip ? rip : "0.0.0.0");
		cu_esp_txp("\",");
		cu_esp_txi((sint32)rport);
	}

	if(with_colon)
		cu_esp_txp(":");
	else
		cu_esp_txp("\r\n");
}

static sint32 cu_esp_ipd_budget_bytes(void)
{
	switch(esp_state.uart_profile){
		case CU_UART_PROFILE_FAST:
			return 1024;
		case CU_UART_PROFILE_DEBUG:
			return 4096;
		case CU_UART_PROFILE_BALANCED:
		default:
			return 2048;
	}
}

sint32 cu_esp_process_ipd(void){
	cu_state_esp_t *es = cu_esp_get_state();
	sint32 ret = 0;
	sint32 budget = cu_esp_ipd_budget_bytes();

	for(sint32 i = 0; i < 4 && budget > 0; i++){

		if(es->socks[i] == ESP_INVALID_SOCKET && !cu_esp_lan_virtual_link_present(es, (uint32)i))
			continue;

		if(es->user_input_mode == ESP_USER_MODE_UNVARNISHED && i > 0)
			break;

		sint32 read_len = budget;
		if(read_len > (sint32)sizeof(es->rx_packet))
			read_len = (sint32)sizeof(es->rx_packet);
		sint32 num_bytes = cu_esp_net_recv((uint32)i, es->rx_packet, read_len, 0);

		if(num_bytes == ESP_SOCKET_ERROR){
			auint last_error = (auint)cu_esp_get_last_error();

			if(last_error != ESP_WOULD_BLOCK && last_error != ESP_EAGAIN){
				print_message("ESP Socket Error, terminating connection %d: %d\n", (int)i, (int)last_error);
				cu_esp_tx_evt_closed((uint8)i);
				cu_esp_close_socket((uint32)i);
				cu_esp_cipbuf_clear_link(es, (uint8)i);
				esp_state.link_is_ssl[i] = 0;
				return 0;
			}
			continue;
		}

		if(num_bytes == 0){
			cu_esp_tx_evt_closed((uint8)i);
			cu_esp_close_socket((uint32)i);
			cu_esp_cipbuf_clear_link(es, (uint8)i);
			esp_state.link_is_ssl[i] = 0;
			return 0;
		}

		if(num_bytes < 0)
			continue;

		ret = num_bytes;
		if(num_bytes >= budget)
			budget = 0;
		else
			budget -= num_bytes;

		if(es->user_input_mode == ESP_USER_MODE_UNVARNISHED){
			cu_esp_txl((const char *)es->rx_packet, (auint)num_bytes);
			continue;
		}

		if(es->cipbuf_recv_mode){
			uint16 pushed = cu_esp_cipbuf_push(es, (uint8)i, (const uint8*)es->rx_packet, (uint16)num_bytes);
			if(pushed)
				cu_esp_tx_ipd_hdr(es, (uint8)i, pushed, 0);
			continue;
		}

		{
			sint32 off = 0;
			while(off < num_bytes){
				uint16 chunk = (uint16)(num_bytes - off);
				if(chunk > 256u) chunk = 256u;

				cu_esp_tx_ipd_hdr(es, (uint8)i, chunk, 1);
				cu_esp_txl((const char *)&es->rx_packet[off], (auint)chunk);

				off += (sint32)chunk;
			}
		}
	}

	return ret;
}

/* ------------------------------------------------------------------------- */
/* Transparent send helper                                                    */
/* ------------------------------------------------------------------------- */
void cu_esp_net_send_unvarnished(sint8 *buf, auint len){
	cu_state_esp_t *es = cu_esp_get_state();

	if(cu_esp_net_send(0, buf, (sint32)len, 0) == ESP_SOCKET_ERROR){
		print_message("ESP ERROR cu_esp_net_send() failed: %d\n", (int)cu_esp_get_last_error());
		es->socks[0] = ESP_INVALID_SOCKET;
		esp_state.link_is_ssl[0] = 0;
		cu_esp_txp_error();
		cu_esp_txp("UNLINKED\r\n");
	}
}

/* ------------------------------------------------------------------------- */
/* Stall / TX buffer                                                          */
/* ------------------------------------------------------------------------- */
void cu_esp_timed_stall(auint cycles){
	uint8 i;
	for(i = 0; i < (uint8)CU_ARRLEN(esp_state.delay_pos); i++){
		if(!esp_state.delay_len[i])
			break;
	}

	if(i == (uint8)CU_ARRLEN(esp_state.delay_pos)){
		cu_esp_txp_error();
		cu_esp_at_bad_command();
		return;
	}

	esp_state.delay_len[i] = cycles;
	esp_state.delay_pos[i] = esp_state.read_buf_pos_in;
}

void cu_esp_txp(const char *s){
	cu_esp_txl(s, (auint)strlen(s));
}

void cu_esp_txl(const char *s, auint len){
	auint buf_sz = (auint)sizeof(esp_state.read_buf);

	auint in = esp_state.read_buf_pos_in;
	auint out = esp_state.read_buf_pos_out;
	auint used = (in >= out) ? (in - out) : ((buf_sz - out) + in);
	auint free = (buf_sz - 1u) - used;

	if(len > free){
		print_message("<<<<BUFFER OVERFLOW>>>>\n");
		esp_state.read_buf_pos_in = esp_state.read_buf_pos_out = 0UL;
		cu_esp_txp_error();
		return;
	}

	while(len){
		auint chunk = buf_sz - esp_state.read_buf_pos_in;
		if(chunk > len)
			chunk = len;

		memcpy((char *)esp_state.read_buf + esp_state.read_buf_pos_in, s, chunk);
		esp_state.read_buf_pos_in += chunk;
		if(esp_state.read_buf_pos_in >= buf_sz)
			esp_state.read_buf_pos_in = 0;

		s += chunk;
		len -= chunk;
	}
}

void cu_esp_txi(sint32 i){
	char buf[32];
	snprintf(buf, sizeof(buf), "%d", (int)i);
	cu_esp_txp(buf);
}

void cu_esp_txp_error(void){ cu_esp_txp("ERROR\r\n"); }
void cu_esp_txp_ok(void){ cu_esp_txp("OK\r\n"); }
static void cu_esp_txp_busy_p(void){ cu_esp_txp("busy p...\r\n"); }

/* ------------------------------------------------------------------------- */
/* Dispatcher                                                                 */
/* ------------------------------------------------------------------------- */
void cu_esp_process_at(sint8 *cmd_buf){
	print_message("PROCESS AT [%s]\n", (char*)cmd_buf);

	if(cu_esp_at_is_busy()){
		cu_esp_txp_busy_p();
		return;
	}

	if(strncmp((char*)cmd_buf, "AT+", 3)){
		if(cmd_buf[0] != 'A' || cmd_buf[1] != 'T'){
			cu_esp_txp_error();
			return;
		}
		if(!strncmp((char*)cmd_buf, "ATE", 3)){
			cu_esp_at_ate(cmd_buf);
			return;
		}
		if(!strncmp((char*)cmd_buf, "AT\r\n", 4)){
			cu_esp_at();
			return;
		}
		cu_esp_at_bad_command();
		return;
	}

	if(cmd_buf[3] == 'C'){

		if(cmd_buf[4] == 'I'){
			if(cmd_buf[5] == 'P'){
				/* CIP* */
				if(!strncmp((char*)&cmd_buf[6], "SEND", 4))
					cu_esp_at_cipsend(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "START", 5))
					cu_esp_at_cipstart(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "CLOSE", 5))
					cu_esp_at_cipclose(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "MODE", 4))
					cu_esp_at_cipmode(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "STATUS", 6))
					cu_esp_at_cipstatus(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "MUX", 3))
					cu_esp_at_cipmux(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "SERVERMAXCONN", 12))
					cu_esp_at_cipservermaxconn(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "SERVER", 6))
					cu_esp_at_cipserver(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "STAMAC", 6))
					cu_esp_at_cipstamac(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "APMAC", 5))
					cu_esp_at_cipapmac(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "STA", 3))
					cu_esp_at_cipsta(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "AP", 2))
					cu_esp_at_cipap(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "DNS", 3))
					cu_esp_at_cipdns(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "DOMAIN", 6))
					cu_esp_at_cipdomain(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "STO", 3))
					cu_esp_at_cipsto(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "DINFO", 5))
					cu_esp_at_cipdinfo(cmd_buf);

				/* SNTP */
				else if(!strncmp((char*)&cmd_buf[6], "SNTPCFG", 7))
					cu_esp_at_cipsntpcfg(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "SNTPTIME", 8))
					cu_esp_at_cipsntptime(cmd_buf);

				/* newer recv aliases first */
				else if(!strncmp((char*)&cmd_buf[6], "RECVMODE", 8))
					cu_esp_at_ciprecvmode(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "RECVLEN", 7))
					cu_esp_at_ciprecvlen(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "RECVDATA", 8))
					cu_esp_at_ciprecvdata(cmd_buf);

				/* original cipbuf names */
				else if(!strncmp((char*)&cmd_buf[6], "BUFRECVMODE", 11))
					cu_esp_at_cipbufrecvmode(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "BUFRECVLEN", 10))
					cu_esp_at_cipbufrecvlen(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "BUFRECVDATA", 11))
					cu_esp_at_cipbufrecvdata(cmd_buf);

				/* SSL config commands */
				else if(!strncmp((char*)&cmd_buf[6], "SSLCONF", 7))
					cu_esp_at_cipsslconf(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "SSLSIZE", 7))
					cu_esp_at_cipsslsize(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "SSLCCONF", 8))
					cu_esp_at_cipsslcconf(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "SSLCSNI", 7))
					cu_esp_at_cipsslcsni(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "SSLCCN", 6))
					cu_esp_at_cipsslccn(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "SSLCALPN", 8))
					cu_esp_at_cipsslcalpn(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "SSLCPSK", 7))
					cu_esp_at_cipsslcpsk(cmd_buf);

				else
					cu_esp_at_bad_command();

			}else{
				/* CI* */
				if(!strncmp((char*)&cmd_buf[5], "FSR", 3))
					cu_esp_at_cifsr(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[5], "OBAUD", 5))
					cu_esp_at_ciobaud(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[5], "UPDATE", 6))
					cu_esp_at_ciupdate(cmd_buf);
				else
					cu_esp_at_bad_command();
			}

		}else if(cmd_buf[4] == 'W'){
			/* CW* */
			if(!strncmp((char*)&cmd_buf[5], "QAP", 3))
				cu_esp_at_cwqap(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5], "LAPOPT", 6))
				cu_esp_at_cwlapopt(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5], "LAP", 3))
				cu_esp_at_cwlap(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5], "LIF", 3))
				cu_esp_at_cwlif(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5], "SAP", 3))
				cu_esp_at_cwsap(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5], "JAP", 3))
				cu_esp_at_cwjap(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5], "MODE", 4))
				cu_esp_at_cwmode(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5], "DHCPS", 5))
				cu_esp_at_cwdhcps(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5], "DHCP", 4))
				cu_esp_at_cwdhcp(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5], "AUTOCONN", 8))
				cu_esp_at_cwautoconn(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5], "STARTSMART", 10))
				cu_esp_at_cwstartsmart(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5], "STOPSMART", 9))
				cu_esp_at_cwstopsmart(cmd_buf);
			else if(!strncmp((char*)&cmd_buf[5], "HOSTNAME", 8))
				cu_esp_at_cwhostname(cmd_buf);
			else
				cu_esp_at_bad_command();
		}else{
			cu_esp_at_bad_command();
		}

	}else if(cmd_buf[3] == 'S'){
		/* SYS* and SLEEP */
		if(!strncmp((char*)&cmd_buf[4], "LEEP", 4))
			cu_esp_at_sleep(cmd_buf);
		else if(!strncmp((char*)&cmd_buf[4], "YSRAM", 5))
			cu_esp_at_sysram(cmd_buf);
		else if(!strncmp((char*)&cmd_buf[4], "YSADC", 5))
			cu_esp_at_sysadc(cmd_buf);
		else if(!strncmp((char*)&cmd_buf[4], "YSIOSETCFG", 10))
			cu_esp_at_sysiosetcfg(cmd_buf);
		else if(!strncmp((char*)&cmd_buf[4], "YSIOGETCFG", 10))
			cu_esp_at_sysiogetcfg(cmd_buf);
		else if(!strncmp((char*)&cmd_buf[4], "YSGPIODIR", 9))
			cu_esp_at_sysgpiodir(cmd_buf);
		else if(!strncmp((char*)&cmd_buf[4], "YSGPIOWRITE", 11))
			cu_esp_at_sysgpiowrite(cmd_buf);
		else if(!strncmp((char*)&cmd_buf[4], "YSGPIOREAD", 10))
			cu_esp_at_sysgpioread(cmd_buf);
		else if(!strncmp((char*)&cmd_buf[4], "YSMSG", 5))
			cu_esp_at_sysmsg(cmd_buf);
		else
			cu_esp_at_bad_command();

	}else{
		/* Misc */
		if(!strncmp((char*)&cmd_buf[3], "GMR", 3))
			cu_esp_at_gmr();
		else if(!strncmp((char*)&cmd_buf[3], "IPR", 3))
			cu_esp_at_ipr(cmd_buf);
		else if(!strncmp((char*)&cmd_buf[3], "UART", 4))
			cu_esp_at_uart(cmd_buf);
		else if(!strncmp((char*)&cmd_buf[3], "GSLP", 4))
			cu_esp_at_gslp(cmd_buf);
		else if(!strncmp((char*)&cmd_buf[3], "RST", 3))
			cu_esp_at_rst();
		else if(!strncmp((char*)&cmd_buf[3], "RFPOWER", 7))
			cu_esp_at_rfpower(cmd_buf);
		else if(!strncmp((char*)&cmd_buf[3], "RFVDD", 5))
			cu_esp_at_rfvdd(cmd_buf);
		else if(!strncmp((char*)&cmd_buf[3], "WPS", 3))
			cu_esp_at_wps(cmd_buf);
		else if(!strncmp((char*)&cmd_buf[3], "PING", 4))
			cu_esp_at_ping(cmd_buf);
		else if(!strncmp((char*)&cmd_buf[3], "RESTORE", 7))
			cu_esp_at_restore(cmd_buf);
		else if(!strncmp((char*)&cmd_buf[3], "MDNS", 4))
			cu_esp_at_mdns(cmd_buf);
		else
			cu_esp_at_bad_command();
	}
}

#endif /* ENABLE_ESP */

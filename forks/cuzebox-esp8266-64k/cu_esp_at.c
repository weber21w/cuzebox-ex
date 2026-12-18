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

#ifdef __EMSCRIPTEN__
	#include <emscripten.h>
	#include <emscripten/websocket.h>
	#include <emscripten/threading.h>
	#include <emscripten/posix_socket.h>
	static EMSCRIPTEN_WEBSOCKET_T bridgeSocket = 0;
#endif

#ifndef CU_ARRLEN
	#define CU_ARRLEN(a)	(sizeof(a) / sizeof((a)[0]))
#endif

/* ------------------------------------------------------------------------- */
/* Escape guard time (real ESP uses ~1s before and after "+++")               */
/* ------------------------------------------------------------------------- */
#define CU_ESP_ESCAPE_GUARD_CYCLES	(ESP_UZEBOX_CORE_FREQUENCY)	/* 1 second */

/* ------------------------------------------------------------------------- */
/* Module state                                                               */
/* ------------------------------------------------------------------------- */
static cu_state_esp_t esp_state;

/* If you already define cu_esp_get_state() elsewhere, delete this one. */
cu_state_esp_t* cu_esp_get_state(void){
	return &esp_state;
}

static void cu_esp_ssl_defaults_if_needed(cu_state_esp_t *es);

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

static sint8* cu_esp_find_eq_or_q(sint8 *cmd_buf){
	sint8 *p = cmd_buf;
	while(*p){
		if(*p == '=' || *p == '?')
			return p;
		p++;
	}
	return p;
}

/* "bad command" helper (some code calls cu_esp_at_txp_bad_command()) */
void cu_esp_at_txp_bad_command(void){
	cu_esp_txp("this no fun\r\n");
}

/* ------------------------------------------------------------------------- */
/* Time                                                                       */
/* ------------------------------------------------------------------------- */
auint cu_esp_get_time_seconds(void){
	return (auint)time(NULL);
}

/* ------------------------------------------------------------------------- */
/* UART timing gates                                                           */
/* ------------------------------------------------------------------------- */
auint cu_esp_uzebox_write_ready(auint cycle){
	if(!esp_state.uart_tx_enabled)
		return 0;

	if(cycle >= esp_state.write_ready_cycle){
		esp_state.write_ready_cycle = 0UL;
		if(esp_state.uart_tx_enabled)
			return (1u << UDRE0);
	}
	return 0;
}

/* ------------------------------------------------------------------------- */
/* CIPBUF ring buffer helpers                                                 */
/* ------------------------------------------------------------------------- */
static void cu_esp_cipbuf_clear_link(cu_state_esp_t *es, uint8 link){
	if(link > ESP_MAX_LINKS) return;
	es->cipbuf_in[link]  = 0;
	es->cipbuf_out[link] = 0;
	es->cipbuf_len[link] = 0;
}

static void cu_esp_cipbuf_clear_all(cu_state_esp_t *es){
	for(uint8 i = 0; i <= ESP_MAX_LINKS; i++)
		cu_esp_cipbuf_clear_link(es, i);
}

/* Drop-oldest policy if full; returns bytes accepted (always == len if link valid) */
static uint16 cu_esp_cipbuf_push(cu_state_esp_t *es, uint8 link, const uint8 *src, uint16 len){
	uint16 in_len = len;

	if(link > ESP_MAX_LINKS)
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
	if(link > ESP_MAX_LINKS) return 0;
	return es->cipbuf_len[link];
}

static uint16 cu_esp_cipbuf_pop(cu_state_esp_t *es, uint8 link, uint8 *dst, uint16 want){
	uint16 got = 0;

	if(link > ESP_MAX_LINKS)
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
/* UART I/O from Uzebox side                                                  */
/* ------------------------------------------------------------------------- */
void cu_esp_uzebox_write(uint8 val, auint cycle){

	if(!esp_state.uart_tx_enabled)
		return;

	esp_state.write_ready_cycle = WRAP32(cycle + esp_state.uart_baud_bits);

	if(esp_state.host_serial_bypass)
		cu_esp_host_serial_write(val);

	if(!esp_state.emulation_model)
		return;

	/* Avoid write_buf overflow */
	{
		auint max = (auint)sizeof(esp_state.write_buf);
		if(esp_state.write_buf_pos_in >= (max - 1u)){
			esp_state.write_buf_pos_in = 0UL;
			esp_state.write_buf[0] = '\0';
			if(esp_state.user_input_mode == ESP_USER_MODE_AT)
				cu_esp_txp_error();
			return;
		}
		esp_state.write_buf[esp_state.write_buf_pos_in++] = (sint8)val;
	}

	/* Echo back typed chars in AT modes */
	if((esp_state.state & ESP_ECHO) && esp_state.user_input_mode < ESP_USER_MODE_UNVARNISHED){
		char ch = (char)val;
		cu_esp_txl(&ch, 1);
	}

	/* UART logging (unchanged behavior) */
	if(esp_state.uart_logging){
		if(esp_state.uart_logging == 1){
			fwrite(&cycle, 1, sizeof(cycle), esp_state.uart_logging_file);
			fputc(1, esp_state.uart_logging_file);
			fputc((val & 0xFF), esp_state.uart_logging_file);
		}else{
			cu_esp_host_serial_write(val);
		}
	}

	if(esp_state.user_input_mode == ESP_USER_MODE_UNVARNISHED){
		/*
		 * Proper-ish "+++" escape with guard time:
		 * - Must be >=1s idle before first '+'
		 * - Must be >=1s idle after third '+'
		 * We implement this by:
		 * - Using last_plus as "last RX byte cycle" while in UNVARNISHED
		 * - Using num_plus as "consecutive plus count in an escape attempt"
		 * - Extending unvarnished_end_cycle to guard-time when escape attempt starts
		 */
		if(val == '+'){
			if(esp_state.num_plus == 0){
				auint dt = WRAP32(cycle - esp_state.last_plus);
				if(esp_state.last_plus != 0 && dt < CU_ESP_ESCAPE_GUARD_CYCLES){
					/* Not enough pre-guard: treat as normal data */
					esp_state.num_plus = 0;
					/* normal flush window */
					if(esp_state.unvarnished_bytes == 0)
						esp_state.unvarnished_end_cycle = WRAP32(cycle + ESP_UNVARNISHED_DELAY);
				}else{
					/* Start escape attempt; hold output until post-guard expires */
					esp_state.num_plus = 1;
					esp_state.unvarnished_end_cycle = WRAP32(cycle + CU_ESP_ESCAPE_GUARD_CYCLES);
				}
			}else{
				/* Continue escape attempt */
				if(esp_state.num_plus < 3)
					esp_state.num_plus++;

				/* Keep post-guard deadline (set on first '+') */
			}
		}else{
			/* Any other byte cancels escape attempt */
			esp_state.num_plus = 0;

			esp_state.unvarnished_bytes++; /* count data to send */
			if(esp_state.unvarnished_bytes == 1){
				esp_state.unvarnished_end_cycle = WRAP32(cycle + ESP_UNVARNISHED_DELAY);
			}
		}

		/* last_plus acts as "last RX byte time" in UNVARNISHED */
		esp_state.last_plus = cycle;

		/* track bytes in window (always increments, including '+') */
		esp_state.unvarnished_bytes++;
		if(esp_state.unvarnished_bytes == 1 && esp_state.unvarnished_end_cycle == 0){
			/* first byte and no deadline yet */
			esp_state.unvarnished_end_cycle = WRAP32(cycle + ESP_UNVARNISHED_DELAY);
		}

		return;
	}

	if(esp_state.user_input_mode == ESP_USER_MODE_SEND){
		if(esp_state.remaining_send_bytes)
			esp_state.remaining_send_bytes--;

		if(esp_state.remaining_send_bytes == 0){
			if(cu_esp_net_send(esp_state.send_to_socket, esp_state.write_buf, (sint32)esp_state.rx_await_bytes, 0) == ESP_SOCKET_ERROR)
				cu_esp_txp_error();
			else
				cu_esp_txp("SEND OK\r\n");

			esp_state.user_input_mode = ESP_USER_MODE_AT;
			esp_state.rx_await_bytes = 0;
			esp_state.write_buf_pos_in = 0;
			esp_state.write_buf[0] = '\0';
		}
		return;
	}

	if(esp_state.user_input_mode == ESP_USER_MODE_AT){
		if(val == '\n' && esp_state.write_buf_pos_in > 1 &&
		   esp_state.write_buf[esp_state.write_buf_pos_in - 2] == '\r'){
			esp_state.write_buf[esp_state.write_buf_pos_in] = '\0';
			cu_esp_process_at(esp_state.write_buf);
			esp_state.write_buf_pos_in = 0UL;
			esp_state.write_buf[0] = '\0';
		}
		return;
	}

	/* ESP_USER_MODE_PASSTHROUGH: handled elsewhere */
}

/* ------------------------------------------------------------------------- */
/* Timer update (delays + transparent flush)                                  */
/* ------------------------------------------------------------------------- */
auint cu_esp_update_timer_counts(auint cycle){

	if(esp_state.host_serial_bypass)
		return 0;

	auint tdelta = WRAP32(cycle - esp_state.last_cycle_tick);
	esp_state.last_cycle_tick = cycle;

	if(esp_state.ip_delay_timer){
		if(esp_state.ip_delay_timer <= tdelta){
			esp_state.ip_delay_timer = 0;
			esp_state.state |= ESP_AP_CONNECTED;
			esp_state.state |= ESP_INTERNET_ACCESS;

			esp_state.ip_delay_timer = ESP_AT_CWJAP_DELAY;

			print_message("ESP: Wifi Got IP\n");
			cu_esp_txp("WIFI GOT IP\r\n");
		}else{
			esp_state.ip_delay_timer -= tdelta;
		}
	}

	if(esp_state.join_delay_timer){
		if(esp_state.join_delay_timer <= tdelta){
			esp_state.join_delay_timer = 0;
			{
				char ap_buffer[128];
				snprintf(ap_buffer, sizeof(ap_buffer), "+CWJAP:%s\r\nOK\r\n", (char*)esp_state.wifi_name);
				cu_esp_txp(ap_buffer);
			}
		}else{
			esp_state.join_delay_timer -= tdelta;
		}
	}

	/* Transparent mode flush / escape decision */
	if(esp_state.user_input_mode == ESP_USER_MODE_UNVARNISHED && esp_state.unvarnished_bytes){

		if(cycle < esp_state.unvarnished_end_cycle &&
		   (esp_state.unvarnished_end_cycle - cycle) > 100000UL){
			esp_state.unvarnished_end_cycle = cycle;
		}

		if(cycle >= esp_state.unvarnished_end_cycle){
			/* Escape: must be exactly "+++" buffered and num_plus==3 (guard-time satisfied by deadline) */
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

			/* Normal flush */
			esp_state.unvarnished_end_cycle = WRAP32(cycle + ESP_UNVARNISHED_DELAY);
			cu_esp_net_send_unvarnished(esp_state.write_buf, esp_state.unvarnished_bytes);

			esp_state.write_buf_pos_in = 0;
			esp_state.unvarnished_bytes = 0;
			esp_state.num_plus = 0;
		}
	}

	/* Update delay slots */
	for(uint8 i = 0; i < (uint8)CU_ARRLEN(esp_state.delay_pos); i++){
		if(!esp_state.delay_len[i])
			continue;
		if(esp_state.delay_len[i] <= tdelta)
			esp_state.delay_len[i] = 0;
		else
			esp_state.delay_len[i] -= tdelta;
	}

	/* Stall check */
	for(uint8 i = 0; i < (uint8)CU_ARRLEN(esp_state.delay_pos); i++){
		if(esp_state.delay_len[i] && esp_state.delay_pos[i] == esp_state.read_buf_pos_out)
			return esp_state.read_buf_pos_out;
	}

	return esp_state.read_buf_pos_in;
}

auint cu_esp_uzebox_read_ready(auint cycle){
	if(esp_state.read_ready_cycle > cycle && (esp_state.read_ready_cycle - cycle) > 100000UL)
		esp_state.read_ready_cycle = cycle;

	if(cycle >= esp_state.read_ready_cycle){
		esp_state.read_ready_cycle = 0UL;

		if(esp_state.host_serial_bypass)
			return (cu_esp_host_serial_rx_bytes_ready() ? (1u << RXC0) : 0u);

		auint buf_next = cu_esp_update_timer_counts(cycle);

		if(esp_state.read_buf_pos_in != esp_state.read_buf_pos_out){
			if(buf_next == esp_state.read_buf_pos_out){
				print_message("<<<<STALL>>>>\n");
				return 0;
			}
			return (1u << RXC0);
		}else if(esp_state.state & ESP_INTERNET_ACCESS){
			if(cu_esp_process_ipd() > 0)
				return (1u << RXC0);
		}
	}
	return 0;
}

auint cu_esp_uzebox_read(auint cycle){
	if(esp_state.host_serial_bypass){
		if(cu_esp_host_serial_rx_bytes_ready())
			esp_state.last_read_byte = (sint8)cu_esp_host_serial_read();
		return (auint)esp_state.last_read_byte;
	}

	if(!esp_state.emulation_model)
		return (auint)esp_state.last_read_byte;

	if(esp_state.read_buf_pos_out == esp_state.read_buf_pos_in){
		print_message("ESP UART: Uzebox read, but no data is buffered\n");
		return (auint)esp_state.last_read_byte;
	}

	auint val = (auint)(uint8)esp_state.read_buf[esp_state.read_buf_pos_out++];
	if(esp_state.read_buf_pos_out >= sizeof(esp_state.read_buf))
		esp_state.read_buf_pos_out = 0UL;

	if(esp_state.uart_logging){
		if(esp_state.uart_logging == 1){
			fwrite(&cycle, 1, sizeof(cycle), esp_state.uart_logging_file);
			fputc(0, esp_state.uart_logging_file);
			fputc((val & 0xFF), esp_state.uart_logging_file);
		}else{
			cu_esp_host_serial_write((uint8)val);
		}
	}

	if(esp_state.read_buf_pos_in == esp_state.read_buf_pos_out){
		esp_state.read_buf_pos_in = esp_state.read_buf_pos_out = 0UL;
		esp_state.last_read_byte = (sint8)val;
	}

	esp_state.read_ready_cycle = WRAP32(cycle + esp_state.uart_baud_bits);

	if(esp_state.uart_rx_enabled)
		return val;

	return 0;
}

/* ------------------------------------------------------------------------- */
/* UART settings modified on Uzebox side                                      */
/* ------------------------------------------------------------------------- */
void cu_esp_uzebox_modify(auint port, auint val, auint cycle){
	print_message("\tESP uzebox modify UART, cycle: %u, port: %u, val: %u\n", (unsigned)cycle, (unsigned)port, (unsigned)val);

	if(esp_state.host_serial_bypass)
		return;

	if(port == CU_IO_UCSR0A){
		esp_state.uart_synchronous = ((val & (3u << UMSEL00)) >> UMSEL00);
		esp_state.uart_double_speed = ((val & (1u << U2X0)) >> U2X0);
		esp_state.uart_ucsr0a = val;

	}else if(port == CU_IO_UCSR0B){
		esp_state.uart_tx_enabled = ((val & (1u << TXEN0)) >> TXEN0);
		esp_state.uart_rx_enabled = ((val & (1u << RXEN0)) >> RXEN0);
		esp_state.uart_ucsr0b = val;

	}else if(port == CU_IO_UCSR0C){
		esp_state.uart_data_bits = 5u + ((val & (3u << UCSZ00)) >> UCSZ00);
		esp_state.uart_stop_bits = 1u + ((val & (1u << USBS0)) >> USBS0);
		esp_state.uart_parity = ((val & (3u << UPM00)) >> UPM00);
		esp_state.uart_ucsr0c = val;

	}else if(port == CU_IO_UBRR0L){
		esp_state.uart_ubrr0l = (val & 0xFFu);
		esp_state.uart_baud_bits &= ~0xFFu;
		esp_state.uart_baud_bits |= esp_state.uart_ubrr0l;

	}else if(port == CU_IO_UBRR0H){
		esp_state.uart_ubrr0h = (val & 0x0Fu);
		esp_state.uart_baud_bits &= ~(0x0F00u);
		esp_state.uart_baud_bits |= (esp_state.uart_ubrr0h << 8);
	}

	esp_state.uart_scramble = 0;

	if(esp_state.uart_synchronous){
		print_message("\t\tESP UART broken: synchronous mode\n");
		esp_state.uart_scramble = 1;
		esp_state.uart_tx_enabled = 0;
		esp_state.uart_rx_enabled = 0;
	}

	if(!esp_state.uart_baud_bits ||
	   (esp_state.uart_baud_bits != esp_state.uart_baud_bits_module) ||
	   (esp_state.uart_data_bits != 8) ||
	   (esp_state.uart_stop_bits != 1) ||
	   (esp_state.uart_parity != 0)){
		print_message("\t\tESP UART broken: faking frame errors\n");
		esp_state.uart_scramble = 1;
	}

	if(!esp_state.uart_tx_enabled || !esp_state.uart_rx_enabled)
		print_message("\t\tESP UART broken: TxE:%u RxE:%u\n", (unsigned)esp_state.uart_tx_enabled, (unsigned)esp_state.uart_rx_enabled);

	print_message("\t\tUCSR0A=0x%02x UCSR0B=0x%02x UCSR0C=0x%02x\n",
		(unsigned)esp_state.uart_ucsr0a, (unsigned)esp_state.uart_ucsr0b, (unsigned)esp_state.uart_ucsr0c);

	print_message("\t\tTx:%u Rx:%u Ubaud:%u Ebaud:%u Stop:%u Parity:%u Data:%u Sync:%u\n",
		(unsigned)esp_state.uart_tx_enabled, (unsigned)esp_state.uart_rx_enabled,
		(unsigned)esp_state.uart_baud_bits, (unsigned)esp_state.uart_baud_bits_module,
		(unsigned)esp_state.uart_stop_bits, (unsigned)esp_state.uart_parity,
		(unsigned)esp_state.uart_data_bits, (unsigned)esp_state.uart_synchronous);

	if(esp_state.uart_tx_enabled && esp_state.uart_rx_enabled && !esp_state.uart_scramble)
		print_message("\t\tESP ^ UART GOOD ^\n");
}

/* ------------------------------------------------------------------------- */
/* Misc helpers                                                               */
/* ------------------------------------------------------------------------- */
auint cu_esp_net_last_error(void){
	return 0;
}

auint cu_esp_atoi(char *str){
	return (auint)atoi(str);
}

/* ------------------------------------------------------------------------- */
/* Reset pin                                                                   */
/* ------------------------------------------------------------------------- */
void cu_esp_reset_pin(uint8 state, auint cycle){
	if(state && esp_state.reset_pin)
		return;

	if(!state){
		if(esp_state.reset_pin){
			esp_state.reset_pin = 0;
			esp_state.last_cycle_tick = cycle;
			cu_esp_reset_uart();
			cu_esp_reset_network();
			print_message("ESP: Shutdown\n");
		}
	}else if(!esp_state.reset_pin){
		esp_state.reset_pin = 1;

		cu_esp_load_config();
		cu_esp_reset_uart();

		/* init default pullups */
		for(int i = 0; i < ESP_GPIO_PIN_COUNT; i++){
			if(i == 0 || i == 1 || i == 3 || i == 9 || i == 10 || i == 16)
				esp_state.gpio_pullup[i] = 1;
			else
				esp_state.gpio_pullup[i] = 0;
		}

		/* init LAN overlay */
		cu_esp_lan_init(&esp_state);

		cu_esp_txp(start_up_string);

		if(esp_state.emulation_model == 0)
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
	p++; /* after '=' */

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
void cu_esp_at_cwlap(sint8 *cmd_buf){
	(void)cmd_buf;

	esp_state.state |= ESP_LIST_APS;

	cu_esp_timed_stall(ESP_AT_CWLAP_DELAY);

	/* Emit LAN-discovered SoftAPs first */
	(void)cu_esp_lan_cwlap_emit(&esp_state);

	/* Then emit the built-in fake list */
	for(sint32 i = 0; i < ESP_NUM_FAKE_APS; i++){
		char ap_buffer[160];
		snprintf(ap_buffer, sizeof(ap_buffer),
			"+CWLAP:(1,\"%s\",-%d,\"%s\")\r\n",
			fake_ap_name[i], (int)(rand() % 100), fake_ap_mac[i]);
		cu_esp_txp(ap_buffer);
		cu_esp_timed_stall(ESP_AT_CWLAP_INTER_DELAY);
	}

#if defined(__GNUC__)
	asm volatile("" : : : "memory");
#endif

	cu_esp_txp_ok();
}

/* ------------------------------------------------------------------------- */
/* AT: CIPSEND                                                                */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipsend(sint8 *cmd_buf){
	const sint8 *p = cmd_buf + 10; /* after "AT+CIPSEND" */
	int conn = 0;
	int len = 0;

	p = cu_esp_skip_ws(p);

	/* query */
	if(p[0] == '?' && p[1] == '\r' && p[2] == '\n'){
		if((esp_state.state & ESP_AP_CONNECTED) && (esp_state.socks[0] != ESP_INVALID_SOCKET))
			cu_esp_txp_ok();
		else
			cu_esp_txp_error();
		return;
	}

	/* transparent: AT+CIPSEND<CRLF> */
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

		/* initialize guard-time tracking to require idle before '+++' */
		esp_state.last_plus = esp_state.last_cycle_tick;
		esp_state.num_plus = 0;

		cu_esp_txp(">");
		return;
	}

	/* fixed length: AT+CIPSEND[=<len>] or AT+CIPSEND=<id>,<len> */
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

	if(!cu_esp_parse_u16_dec(&p, &len) || len <= 0 || len >= (int)sizeof(esp_state.write_buf) || !cu_esp_expect_crlf(p)){
		cu_esp_txp_error();
		return;
	}

	if(!(esp_state.state & ESP_AP_CONNECTED) || esp_state.socks[conn] == ESP_INVALID_SOCKET){
		cu_esp_txp_error();
		return;
	}

	esp_state.send_to_socket = (uint32)conn;
	esp_state.rx_await_bytes = (uint32)len;
	esp_state.remaining_send_bytes = (auint)len;
	esp_state.write_buf_pos_in = 0;
	esp_state.user_input_mode = ESP_USER_MODE_SEND;
	cu_esp_txp(">");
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

		if(esp_state.state & ESP_AP_CONNECTED){
			char ap_buffer[256];
			snprintf(ap_buffer, sizeof(ap_buffer),
				"+CWJAP:%s,%s,%u,%d\r\nOK\r\n",
				(char*)esp_state.wifi_name, (char*)esp_state.wifi_mac,
				(unsigned)esp_state.wifi_channel, (int)esp_state.wifi_rssi);
			cu_esp_txp(ap_buffer);
		}else{
			cu_esp_txp("ERROR\r\n");
		}
		return;
	}

	/* set */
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

	snprintf((char *)esp_state.wifi_name, sizeof(esp_state.wifi_name), "%s", (char *)ssid);
	snprintf((char *)esp_state.wifi_pass, sizeof(esp_state.wifi_pass), "%s", (char *)pass);
	if(save_def)
		esp_state.flash_dirty = 1;

	/* clear connected flags; connection completes asynchronously (existing behavior) */
	esp_state.wifi_channel = ESP_DEFAULT_CHANNEL;
	esp_state.wifi_rssi = -30;
	esp_state.state &= ~ESP_AP_CONNECTED;
	esp_state.state &= ~ESP_INTERNET_ACCESS;

	esp_state.join_delay_timer = ESP_AT_CWJAP_DELAY + ((auint)(rand() % 1000) * ESP_AT_MS_DELAY);
	esp_state.ip_delay_timer = esp_state.join_delay_timer + ESP_AT_CWJAP_DELAY;

	/* LAN overlay gets a chance to initiate join bridging */
	cu_esp_lan_on_station_change(&esp_state);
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
static void cu_esp_upper_inplace(sint8 *s){
	while(*s){
		if(*s >= 'a' && *s <= 'z')
			*s = (sint8)(*s - ('a' - 'A'));
		s++;
	}
}

void cu_esp_at_cipstart(sint8 *cmd_buf){
	const sint8 *p = cmd_buf + 11; /* after "AT+CIPSTART" */
	int conn = 0;
	int port = 0;
	sint32 type = 0;
	sint8 proto[8];
	sint8 host[129];

	/* query */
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

	cu_esp_upper_inplace(proto);

	if(!strcmp((char*)proto, "TCP")){
		type = ESP_PROTO_TCP;
	}else if(!strcmp((char*)proto, "UDP")){
		type = ESP_PROTO_UDP;
	}else if(!strcmp((char*)proto, "SSL")){
		type = (ESP_PROTO_TCP | ESP_PROTO_SSL);
	}else{
		cu_esp_txp_error();
		return;
	}

	if(!cu_esp_parse_quoted_str(&p, host, (auint)sizeof(host), 0) || !cu_esp_expect_char(&p, ',')){
		cu_esp_txp_error();
		return;
	}

	if(!cu_esp_parse_u16_dec(&p, &port) || port <= 0){
		cu_esp_txp_error();
		return;
	}

	/* Optional trailing args (common): ,<keepalive> for TCP/SSL.
	   We accept and ignore for now. */
	p = cu_esp_skip_ws(p);
	if(*p == ','){
		p++;
		/* parse and ignore one decimal int (keepalive) */
		sint32 ka = 0;
		if(!cu_esp_parse_s32_dec(&p, &ka)){
			cu_esp_txp_error();
			return;
		}
		p = cu_esp_skip_ws(p);
	}

	if(!cu_esp_expect_crlf(p)){
		cu_esp_txp_error();
		return;
	}

	/* If already open, reject (matches your current behavior) */
	if(esp_state.socks[conn] != ESP_INVALID_SOCKET){
		cu_esp_txp_error();
		return;
	}

	/* Keep both arrays consistent during refactor */
	esp_state.protocol[conn] = (uint32)type;
	esp_state.proto[conn] = (uint32)type;

	if(cu_esp_net_connect(host, (uint32)conn, (uint32)port, (uint32)type) == 0){
		cu_esp_txp("OK\r\nLinked\r\n");
	}else{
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
		/* single */
		if(strstr((const char*)cmd_buf, "\r\n") == NULL){
			cu_esp_txp_error();
			return;
		}
		cu_esp_close_socket(0);
		cu_esp_txp("CLOSED\r\n");
		return;
	}

	/* mux */
	{
		const sint8 *e = (const sint8*)strchr((const char*)cmd_buf, '=');
		auint link = 0;

		if(!e){
			cu_esp_txp_error();
			return;
		}
		e++;

		if(!cu_esp_parse_u32_8(e, &link, NULL) || link > 5u){
			cu_esp_txp_error();
			return;
		}

		if(link == 5u){
			for(uint32 i = 0; i < 4; i++)
				cu_esp_close_socket(i);
			cu_esp_txp("CLOSED\r\n");
			return;
		}

		cu_esp_close_socket((uint32)link);
		cu_esp_txp("CLOSED\r\n");
	}
}

/* ------------------------------------------------------------------------- */
/* AT: CIPSTATUS                                                              */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipstatus(sint8 *cmd_buf){
	(void)cmd_buf;

	cu_esp_txp("status:\r\n");

	for(uint32 i = 0; i < 4; i++){
		if(esp_state.socks[i] == ESP_INVALID_SOCKET)
			continue;

		cu_esp_txp("+CIPSTATUS:");
		cu_esp_txi((sint32)i);

	if(esp_state.protocol[i] & ESP_PROTO_SSL)
		cu_esp_txp(",\"SSL\",");
	else if(esp_state.protocol[i] & ESP_PROTO_UDP)
		cu_esp_txp(",\"UDP\",");
	else
		cu_esp_txp(",\"TCP\",");


		cu_esp_txp("127.0.0.1,1000,0\r\n");
	}

	cu_esp_txp_ok();
}

/* ------------------------------------------------------------------------- */
/* AT: CIPSERVER (your updated version kept; unchanged here)                  */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipserver(sint8 *cmd_buf){
	cu_state_esp_t *st = cu_esp_get_state();
	const char *cmd = (const char*)cmd_buf;
	const char *p;
	uint32 mode_u32 = 0;
	uint32 port_u32 = 0;
	uint16 port;
	static uint16 last_port = 333;

	p = strstr(cmd, "AT+CIPSERVER");
	if(!p){
		cu_esp_at_txp_bad_command();
		return;
	}
	p += 12;

	while(*p == ' ' || *p == '\t') p++;

	if(*p == '=' && p[1] == '?'){
		cu_esp_txp("+CIPSERVER:(0,1),(1-65535)\r\n\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(*p == '?'){
		uint16 qport = last_port;
		uint32 running = (st->listen_socket != ESP_INVALID_SOCKET) ? 1u : 0u;

		if(st->listen_socket != ESP_INVALID_SOCKET){
			uint16 netp = st->sock_info[ESP_MAX_LINKS].sin_port;
			if(netp)
				qport = (uint16)ntohs(netp);
		}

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

	while(*p == ' ' || *p == '\t') p++;
	if(*p < '0' || *p > '9'){
		cu_esp_at_txp_bad_command();
		return;
	}
	mode_u32 = 0;
	while(*p >= '0' && *p <= '9'){
		mode_u32 = (mode_u32 * 10u) + (uint32)(*p - '0');
		p++;
	}
	while(*p == ' ' || *p == '\t') p++;

	port_u32 = (uint32)last_port;
	if(*p == ','){
		p++;
		while(*p == ' ' || *p == '\t') p++;
		if(*p < '0' || *p > '9'){
			cu_esp_at_txp_bad_command();
			return;
		}
		port_u32 = 0;
		while(*p >= '0' && *p <= '9'){
			port_u32 = (port_u32 * 10u) + (uint32)(*p - '0');
			p++;
		}
		while(*p == ' ' || *p == '\t') p++;
	}

	while(*p && *p != '\r' && *p != '\n') p++;

	if(mode_u32 > 1u || port_u32 < 1u || port_u32 > 65535u){
		cu_esp_txp_error();
		return;
	}
	port = (uint16)port_u32;

	if(!(st->state & ESP_MUX)){
		cu_esp_txp_error();
		return;
	}

	if(mode_u32 == 0u){
		if(st->listen_socket != ESP_INVALID_SOCKET){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
			closesocket(st->listen_socket);
#else
			close(st->listen_socket);
#endif
			st->listen_socket = ESP_INVALID_SOCKET;
		}

		for(uint32 i = 0; i < ESP_MAX_LINKS; i++)
			cu_esp_close_socket(i);

		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		cu_esp_txp_ok();
		return;
	}

	{
		ESP_SOCKET s;
		int opt = 1;

		if(st->listen_socket != ESP_INVALID_SOCKET){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
			closesocket(st->listen_socket);
#else
			close(st->listen_socket);
#endif
			st->listen_socket = ESP_INVALID_SOCKET;
		}

		s = (ESP_SOCKET)socket(AF_INET, SOCK_STREAM, 0);
		if(s == ESP_INVALID_SOCKET){
			cu_esp_txp_error();
			return;
		}

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
		setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&opt, (int)sizeof(opt));
		{
			u_long nb = 1;
			ioctlsocket(s, FIONBIO, &nb);
		}
#else
		setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &opt, (socklen_t)sizeof(opt));
		{
			int nb = 1;
			ioctl(s, FIONBIO, &nb);
		}
#endif

		memset(&st->sock_info[ESP_MAX_LINKS], 0, sizeof(st->sock_info[ESP_MAX_LINKS]));
		st->sock_info[ESP_MAX_LINKS].sin_family = AF_INET;
		st->sock_info[ESP_MAX_LINKS].sin_addr.s_addr = htonl(INADDR_ANY);
		st->sock_info[ESP_MAX_LINKS].sin_port = htons(port);

		if(bind(s, (struct sockaddr*)&st->sock_info[ESP_MAX_LINKS], (int)sizeof(st->sock_info[ESP_MAX_LINKS])) < 0){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
			closesocket(s);
#else
			close(s);
#endif
			cu_esp_txp_error();
			return;
		}

		if(listen(s, (int)ESP_MAX_LINKS) < 0){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
			closesocket(s);
#else
			close(s);
#endif
			cu_esp_txp_error();
			return;
		}

		st->listen_socket = s;
		st->server_timer = 0;
		st->server_timeout = 7200u;

		last_port = port;

		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		cu_esp_txp_ok();
	}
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
		for(sint32 s = 1; s < 4; s++)
			cu_esp_close_socket((uint32)s);
	}else{
		esp_state.state |= ESP_MUX;
	}

	cu_esp_txp_ok();
}

/* ------------------------------------------------------------------------- */
/* AT: "this no fun"                                                          */
/* ------------------------------------------------------------------------- */
void cu_esp_at_bad_command(void){
	cu_esp_txp("this no fun\r\n");
}

/* ------------------------------------------------------------------------- */
/* AT: CWQAP                                                                  */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cwqap(sint8 *cmd_buf){
	(void)cmd_buf;

	cu_esp_close_socket(ESP_ALL_CONNECTIONS);
	esp_state.state &= ~ESP_AP_CONNECTED;
	esp_state.state &= ~ESP_INTERNET_ACCESS;

	cu_esp_lan_on_station_change(&esp_state);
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
/* AT: CWLIF / CWDHCP (stub)                                                  */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cwlif(sint8 *cmd_buf){
	(void)cmd_buf;
	cu_esp_timed_stall(ESP_AT_OK_DELAY);
	cu_esp_txp_ok();
}

void cu_esp_at_cwdhcp(sint8 *cmd_buf){
	(void)cmd_buf;
	cu_esp_timed_stall(ESP_AT_OK_DELAY);
	cu_esp_txp_ok();
}

/* ------------------------------------------------------------------------- */
/* CIPSTAMAC / CIPAPMAC (support _CUR/_DEF)                                   */
/* ------------------------------------------------------------------------- */
void cu_esp_at_cipstamac(sint8 *cmd_buf){
	const char *s = (const char*)cmd_buf;
	const char *q = strchr(s, '?');
	const char *e = strchr(s, '=');

	if(q && (!e || q < e)){
		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		cu_esp_txp("+CIPSTAMAC:\"");
		cu_esp_txp((char *)esp_state.station_mac);
		cu_esp_txp("\"\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(e){
		const sint8 *p = (const sint8*)(e + 1);
		char mac[18];

		if(!cu_esp_parse_quoted_mac(&p, mac) || !cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}

		snprintf((char*)esp_state.station_mac, sizeof(esp_state.station_mac), "%s", mac);
		esp_state.flash_dirty = 1;

		cu_esp_lan_on_station_change(&esp_state);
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
		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		cu_esp_txp("+CIPAPMAC:\"");
		cu_esp_txp((char *)esp_state.soft_ap_mac);
		cu_esp_txp("\"\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(e){
		const sint8 *p = (const sint8*)(e + 1);
		char mac[18];

		if(!cu_esp_parse_quoted_mac(&p, mac) || !cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}

		snprintf((char*)esp_state.soft_ap_mac, sizeof(esp_state.soft_ap_mac), "%s", mac);
		esp_state.flash_dirty = 1;

		cu_esp_lan_on_softap_change(&esp_state);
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
		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		cu_esp_txp("+CIPSTA:\"");
		cu_esp_txp((char *)esp_state.station_ip);
		cu_esp_txp("\"\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(e){
		const sint8 *p = (const sint8*)(e + 1);
		sint8 ip[64];

		if(!cu_esp_parse_quoted_str(&p, ip, (auint)sizeof(ip), 0) || !cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}

		snprintf((char *)esp_state.station_ip, sizeof(esp_state.station_ip), "%s", (char *)ip);
		esp_state.flash_dirty = 1;

		cu_esp_lan_on_station_change(&esp_state);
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
		cu_esp_timed_stall(ESP_AT_OK_DELAY);
		cu_esp_txp("+CIPAP:\"");
		cu_esp_txp((char *)esp_state.soft_ap_ip);
		cu_esp_txp("\"\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(e){
		const sint8 *p = (const sint8*)(e + 1);
		sint8 ip[64];

		if(!cu_esp_parse_quoted_str(&p, ip, (auint)sizeof(ip), 0) || !cu_esp_expect_crlf(p)){
			cu_esp_txp_error();
			return;
		}

		snprintf((char *)esp_state.soft_ap_ip, sizeof(esp_state.soft_ap_ip), "%s", (char *)ip);
		esp_state.flash_dirty = 1;

		cu_esp_lan_on_softap_change(&esp_state);
		cu_esp_txp_ok();
		return;
	}

	cu_esp_txp_error();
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

static void cu_esp_ssl_defaults_if_needed(cu_state_esp_t *es){
	if(es->ssl_rx_buf_size == 0)
		es->ssl_rx_buf_size = 4096;
}

/* AT+CIPSSLCONF */
void cu_esp_at_cipsslconf(sint8 *cmd_buf){
	cu_state_esp_t *es = cu_esp_get_state();
	sint8 *p = cu_esp_find_eq_or_q(cmd_buf);

	/* help */
	if(*p == '=' && p[1] == '?'){
		cu_esp_txp("+CIPSSLCONF:(0-3),(0-2),(0-2),(0-7200),\"sni\"\r\n");
		cu_esp_txp_ok();
		return;
	}

	/* query */
	if(*p == '?'){
		cu_esp_ssl_defaults_if_needed(es);

		if(es->state & ESP_MUX){
			for(sint32 i=0;i<(sint32)ESP_MAX_LINKS;i++){
				cu_esp_txp("+CIPSSLCONF:");
				cu_esp_txi(i);
				cu_esp_txp(",");
				cu_esp_txi(es->ssl_auth_mode[i]);
				cu_esp_txp(",");
				cu_esp_txi(es->ssl_pki_num[i]);
				cu_esp_txp(",");
				cu_esp_txi(es->ssl_ca_num[i]);
				cu_esp_txp(",");
				cu_esp_txi(es->ssl_keep_alive[i]);
				cu_esp_txp(",\"");
				cu_esp_txp((const char*)es->ssl_sni[i]);
				cu_esp_txp("\"\r\n");
			}
		}else{
			cu_esp_txp("+CIPSSLCONF:");
			cu_esp_txi(es->ssl_auth_mode[0]);
			cu_esp_txp(",");
			cu_esp_txi(es->ssl_pki_num[0]);
			cu_esp_txp(",");
			cu_esp_txi(es->ssl_ca_num[0]);
			cu_esp_txp(",");
			cu_esp_txi(es->ssl_keep_alive[0]);
			cu_esp_txp(",\"");
			cu_esp_txp((const char*)es->ssl_sni[0]);
			cu_esp_txp("\"\r\n");
		}
		cu_esp_txp_ok();
		return;
	}

	/* set */
	if(*p == '='){
		const sint8 *q = (const sint8*)(p + 1);
		sint32 link = 0;
		sint32 auth = 0, pki = 0, ca = 0, ka = 0;
		sint8 sni[ESP_SSL_SNI_MAX];
		sni[0] = 0;

		cu_esp_ssl_defaults_if_needed(es);

		if(es->state & ESP_MUX){
			if(!cu_esp_parse_s32_dec(&q, &link) || link < 0 || link >= (sint32)ESP_MAX_LINKS ||
			   !cu_esp_expect_char(&q, ',')){
				cu_esp_txp_error();
				return;
			}
		}

		if(!cu_esp_parse_s32_dec(&q, &auth) || !cu_esp_expect_char(&q, ',') ||
		   !cu_esp_parse_s32_dec(&q, &pki)  || !cu_esp_expect_char(&q, ',') ||
		   !cu_esp_parse_s32_dec(&q, &ca)){
			cu_esp_txp_error();
			return;
		}

		q = cu_esp_skip_ws(q);
		if(*q == ','){
			q++;
			if(!cu_esp_parse_s32_dec(&q, &ka)){
				cu_esp_txp_error();
				return;
			}
			q = cu_esp_skip_ws(q);
			if(*q == ','){
				q++;
				if(!cu_esp_parse_quoted_str(&q, sni, (auint)sizeof(sni), 1)){
					cu_esp_txp_error();
					return;
				}
			}
		}

		if(!cu_esp_expect_crlf(q)){
			cu_esp_txp_error();
			return;
		}

		if(auth < 0 || auth > 3 || pki < 0 || pki > 2 || ca < 0 || ca > 2 || ka < 0 || ka > 7200){
			cu_esp_txp_error();
			return;
		}

		es->ssl_auth_mode[link] = (uint8)auth;
		es->ssl_pki_num[link] = (uint8)pki;
		es->ssl_ca_num[link]  = (uint8)ca;
		es->ssl_keep_alive[link] = (uint16)ka;

		if(sni[0])
			snprintf((char*)es->ssl_sni[link], ESP_SSL_SNI_MAX, "%s", (char*)sni);
		else
			es->ssl_sni[link][0] = 0;

		es->flash_dirty = 1;
		cu_esp_txp_ok();
		return;
	}

	cu_esp_txp_error();
}

/* AT+CIPSSLSIZE */
void cu_esp_at_cipsslsize(sint8 *cmd_buf){
	cu_state_esp_t *es = cu_esp_get_state();
	sint8 *p = cu_esp_find_eq_or_q(cmd_buf);

	cu_esp_ssl_defaults_if_needed(es);

	if(*p == '=' && p[1] == '?'){
		cu_esp_txp("+CIPSSLSIZE:(512,1024,2048,4096,8192,16384)\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(*p == '?' || *p == 0){
		cu_esp_txp("+CIPSSLSIZE:");
		cu_esp_txi((sint32)es->ssl_rx_buf_size);
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();
		return;
	}

	if(*p == '='){
		const sint8 *q = (const sint8*)(p + 1);
		int v = 0;

		if(!cu_esp_parse_u16_dec(&q, &v) || !cu_esp_expect_crlf(q)){
			cu_esp_txp_error();
			return;
		}

		if(v != 512 && v != 1024 && v != 2048 && v != 4096 && v != 8192 && v != 16384){
			cu_esp_txp_error();
			return;
		}

		es->ssl_rx_buf_size = (uint16)v;
		es->flash_dirty = 1;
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
	cu_esp_txp("+CIFSR:");
	cu_esp_txp((char *)esp_state.wifi_ip);
	cu_esp_txp("\r\n");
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

	/* query */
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

	/* clear: command ends right away */
	if(!e){
		/* accept bare CRLF as reset-to-defaults */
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

	/* set: AT+CIPSNTPCFG=<en>,<tz>[,"s0"[,"s1"[,"s2"]]] */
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

		/* optional servers */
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
/* SYSADC / SYSRAM / CWLAPOPT / CWHOSTNAME stubs                              */
/* ------------------------------------------------------------------------- */
void cu_esp_at_sysadc(sint8 *cmd_buf){ (void)cmd_buf; }
void cu_esp_at_sysram(sint8 *cmd_buf){
	(void)cmd_buf;
	cu_esp_txp("+SYSRAM:148408,84044\r\n");
	cu_esp_txp_ok();
}
void cu_esp_at_cwlapopt(sint8 *cmd_buf){ (void)cmd_buf; }

void cu_esp_at_cwhostname(sint8 *cmd_buf){
	(void)cmd_buf;
	/* TODO: implement properly; for now just OK to keep firmware happy */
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
		auint mode = cu_esp_atoi((char*)(e + 1));
		if(mode > 1u){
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
		auint id = cu_esp_atoi((char*)(e + 1));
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
	const char *s = (const char*)cmd_buf;
	const char *e = strchr(s, '=');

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
		const char *c = strchr(e, ',');
		auint id, req;
		uint16 avail, take;
		uint8 tmp[256];

		if(!c){
			cu_esp_txp_error();
			return;
		}

		id = (auint)atoi(e);
		req = (auint)atoi(c + 1);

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
		auint req = (auint)atoi(e);
		uint16 avail, take;
		uint8 tmp[256];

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
/* RFPOWER (rewritten concise)                                                */
/* ------------------------------------------------------------------------- */
void cu_esp_at_rfpower(sint8 *cmd_buf){
	const char *s = (const char*)cmd_buf;
	const char *q = strchr(s, '?');
	const char *e = strchr(s, '=');

	/* query */
	if(q && (!e || q < e)){
		cu_esp_txp("+RFPOWER:");
		cu_esp_txi((sint32)esp_state.rf_power);
		cu_esp_txp("\r\n");
		cu_esp_txp_ok();
		return;
	}

	/* set */
	if(e){
		auint v = (auint)atoi(e + 1);
		/* Range 0..82, unit 0.25dBm */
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
/* RFVDD (as you had)                                                         */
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
/* PING (unchanged)                                                           */
/* ------------------------------------------------------------------------- */
void cu_esp_at_ping(sint8 *cmd_buf){
	sint8 *p = cmd_buf + 8; /* "AT+PING=" */
	char host[256];
	sint16 timeout_ms = 5000;
	sint16 rtt_ms = -1;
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

	rtt_ms = -1;

	if(esp_state.ping_sock[0] >= 0)
		rtt_ms = ping_icmp_raw(host, timeout_ms);
	if(rtt_ms < 0 && esp_state.ping_sock[1] >= 0)
		rtt_ms = ping_udp(host, timeout_ms);
	if(rtt_ms < 0 && esp_state.ping_sock[2] >= 0)
		rtt_ms = ping_tcp(host, 443, timeout_ms);

	if(rtt_ms < 0){
		cu_esp_txp_error();
		return;
	}

	cu_esp_txp("+PING:");
	cu_esp_txi((sint32)rtt_ms);
	cu_esp_txp("\r\n\r\nOK\r\n");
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

	/* reset LAN overlay state (keep local_mac) */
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

	/* U2X=1: UBRR = (F_CPU/(8*baud)) - 1 */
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
	/* We only model baud; the other fields are accepted/stored loosely */
	cu_esp_txp("+UART_CUR:");
	cu_esp_txi((sint32)esp_state.baud_rate);
	cu_esp_txp(",8,1,0,0\r\n");
	cu_esp_txp_ok();
}

void cu_esp_at_uart(sint8 *cmd_buf){
	const char *s = (const char*)cmd_buf;
	const char *q = strchr(s, '?');
	const char *e = strchr(s, '=');

	/* query */
	if(q && (!e || q < e)){
		cu_esp_uart_emit();
		return;
	}

	/* set */
	if(e){
		const sint8 *p = (const sint8*)(e + 1);
		int baud = 0;
		int db = 0, sb = 0, par = 0, flow = 0;

		if(!cu_esp_parse_u16_dec(&p, &baud)){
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

		/* accept common config; Tank Fu uses 19200,8,1,0,0 */
		if(db != 8 || sb != 1 || par != 0){
			/* We could accept more, but emulator UART framing is fixed anyway */
			cu_esp_txp_error();
			return;
		}

		if(cu_esp_set_baud_rate((auint)baud)){
			cu_esp_txp_error();
			return;
		}

		esp_state.flash_dirty = 1;
		cu_esp_txp_ok();
		return;
	}

	cu_esp_txp_error();
}

/* optional separate entrypoints if your dispatcher calls them */
void cu_esp_at_uart_cur(sint8 *cmd_buf){ cu_esp_at_uart(cmd_buf); }

/* ------------------------------------------------------------------------- */
/* MDNS / SSL / DNS / DOMAIN / SERVERMAXCONN / CIPRECV* etc                   */
/*                                                                            */
/* NOTE: You already had implementations for these in your prior combined     */
/* file. Keep those as-is in this unit or split them out. The request here    */
/* was to fix: RFPOWER, +++ guard-time, UART, CIPSNTPCFG, and remove the       */
/* duplicate helper blocks that were causing compile problems.                */
/* ------------------------------------------------------------------------- */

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

sint32 cu_esp_process_ipd(void){
	cu_state_esp_t *es = cu_esp_get_state();
	sint32 ret = 0;

	for(sint32 i = 0; i < 4; i++){

		if(es->socks[i] == ESP_INVALID_SOCKET)
			continue;

		if(es->user_input_mode == ESP_USER_MODE_UNVARNISHED && i > 0)
			break;

		sint32 num_bytes = cu_esp_net_recv((uint32)i, es->rx_packet, (sint32)sizeof(es->rx_packet), 0);

		if(num_bytes == ESP_SOCKET_ERROR){
			auint last_error = (auint)cu_esp_get_last_error();

			if(last_error != ESP_WOULD_BLOCK && last_error != ESP_EAGAIN){
				print_message("ESP Socket Error, terminating connection %d: %d\n", (int)i, (int)last_error);

				if(es->state & ESP_MUX){
					cu_esp_txp("CLOSED ");
					cu_esp_txi(i);
					cu_esp_txp("\r\n");
				}else{
					cu_esp_txp("CLOSED\r\n");
				}

				cu_esp_close_socket((uint32)i);
				cu_esp_cipbuf_clear_link(es, (uint8)i);
				return 0;
			}
			continue;
		}

		if(num_bytes <= 0)
			continue;

		ret = num_bytes;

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
		cu_esp_txp_error();
		cu_esp_txp("UNLINKED\r\n");
	}
}

/* ------------------------------------------------------------------------- */
/* Stall / TX buffer                                                         */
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

void cu_esp_reset_uart(void){
	if(esp_state.uart_baud_bits_module_default == 0){
		esp_state.uart_baud_bits_module_default = ESP_FACTORY_DEFAULT_BAUD_BITS;
		esp_state.baud_rate = ESP_FACTORY_BAUD_RATE;
	}

	esp_state.uart_baud_bits_module = esp_state.uart_baud_bits_module_default;
	esp_state.read_buf_pos_in = esp_state.read_buf_pos_out = 0UL;
	esp_state.state |= ESP_ECHO;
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

/* ------------------------------------------------------------------------- */
/* Dispatcher                                                                 */
/* ------------------------------------------------------------------------- */
void cu_esp_process_at(sint8 *cmd_buf){
	print_message("PROCESS AT [%s]\n", (char*)cmd_buf);

	/* non-AT+ cases */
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

	/* AT+... dispatcher */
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
				else if(!strncmp((char*)&cmd_buf[6], "STO", 3))
					cu_esp_at_cipsto(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "DINFO", 5))
					cu_esp_at_cipdinfo(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "SNTPCFG", 7))
					cu_esp_at_cipsntpcfg(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "SNTPTIME", 8))
					cu_esp_at_cipsntptime(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "SSLSIZE", 7))
					cu_esp_at_cipsslsize(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "SSLCONF", 7))
					cu_esp_at_cipsslconf(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "BUFRECVMODE", 11))
					cu_esp_at_cipbufrecvmode(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "BUFRECVLEN", 10))
					cu_esp_at_cipbufrecvlen(cmd_buf);
				else if(!strncmp((char*)&cmd_buf[6], "BUFRECVDATA", 11))
					cu_esp_at_cipbufrecvdata(cmd_buf);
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
		else
			cu_esp_at_bad_command();
	}
}

/*
 *  ESP8266 peripheral (on UART)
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

#ifndef CU_ESP_H
#define CU_ESP_H

#include "types.h"
#include <stdio.h> /* FILE */

/* ------------------------------------------------------------------------- */
/* Platform headers                                                           */
/* ------------------------------------------------------------------------- */

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	#ifndef WIN32_LEAN_AND_MEAN
		#define WIN32_LEAN_AND_MEAN
	#endif
	#include <winsock2.h>
	#include <ws2tcpip.h>
	#include <windows.h>
#else
	#include <sys/socket.h>
	#include <sys/ioctl.h>
	#include <netinet/in.h>
	#include <netinet/tcp.h>
	#include <arpa/inet.h>
	#include <netdb.h>
	#include <unistd.h>
	#include <errno.h>
#endif

/* ------------------------------------------------------------------------- */
/* Core constants                                                             */
/* ------------------------------------------------------------------------- */

#define ESP_GPIO_PIN_COUNT	17	/* not all are usable... */

#define ESP_AP_CONNECTED	1
#define ESP_AWAITING_SEND	2
#define ESP_START_UP		8
#define ESP_READY		16
#define ESP_MUX			32
#define ESP_ECHO		64
#define ESP_PROTO_TCP		128
#define ESP_PROTO_SSL		256
#define ESP_PROTO_UDP		512
#define ESP_ALL_CONNECTIONS	1024
#define ESP_INTERNET_ACCESS	2048
#define ESP_LIST_APS		4096
#define ESP_CIPDINFO		8192
#define ESP_SMARTCONFIG_ACTIVE	16384
#define ESP_AUTOCONNECT		32768

#define ESP_AS_AP			1
#define ESP_AS_STA			2
#define ESP_AS_AP_STA			3

#define ESP_MODE_TEXT			0

#define ESP_USER_MODE_AT		0
#define ESP_USER_MODE_SEND		1
#define ESP_USER_MODE_UNVARNISHED	2
#define ESP_USER_MODE_PASSTHROUGH	3

#define ESP_WIFI_MODE_STATION		1
#define ESP_WIFI_MODE_SOFTAP		2
#define ESP_WIFI_MODE_SOFTAP_STATION	3

#define ESP_FACTORY_DEFAULT_BAUD_BITS	30	/* default “baud bits” value */
#define ESP_FACTORY_BAUD_RATE		9600

#define ESP_BIN_ECHO			1
#define ESP_BIN_CONNECT			2
#define ESP_BIN_DISCONNECT		3
#define ESP_BIN_SEND			4
#define ESP_BIN_SEND_BIG		5

#define ESP_SERIAL_OPEN_ERROR		-1

#define ESP_UART_AWAITING_COMMAND	4096
#define ESP_UART_AWAITING_TIME		8192
#define ESP_UART_AWAITING_PAYLOAD	16384

#define ESP_DID_FIRST_TICK				32768
#define ESP_UZEBOX_ACKNOWLEDGED_THREAD		65536

/* Timing */
#define ESP_UZEBOX_CORE_FREQUENCY	28636363UL
#define ESP_RESET_BOOT_DELAY		(ESP_UZEBOX_CORE_FREQUENCY + (ESP_UZEBOX_CORE_FREQUENCY >> 2))
#define ESP_AT_MS_DELAY			(ESP_UZEBOX_CORE_FREQUENCY / 1000UL)
#define ESP_AT_OK_DELAY			(ESP_AT_MS_DELAY)
#define ESP_AT_CWLAP_DELAY		(4000UL * ESP_AT_MS_DELAY)
#define ESP_AT_CWLAP_INTER_DELAY	(6UL * ESP_AT_MS_DELAY)
#define ESP_AT_CWJAP_DELAY		(1800UL * ESP_AT_MS_DELAY)
#define ESP_AT_IP_DELAY			(100UL * ESP_AT_MS_DELAY)
#define ESP_UNVARNISHED_DELAY		(20UL * ESP_AT_MS_DELAY * 3UL)
#define ESP_AT_RST_DELAY		(ESP_AT_OK_DELAY)
#define ESP_SNTP_NET_DELAY		(40UL * ESP_AT_MS_DELAY)

#define ESP_DEFAULT_CHANNEL		7
#define ESP_DEFAULT_RECONN_INTERVAL	1
#define ESP_DEFAULT_LISTEN_INTERVAL	3
#define ESP_DEFAULT_SCAN_MODE		1
#define ESP_DEFAULT_JAP_TIMEOUT		15
#define ESP_DEFAULT_PMF			0

#define ESP_DEFAULT_COUNTRY_POLICY	1
#define ESP_DEFAULT_COUNTRY_CODE	"US"
#define ESP_DEFAULT_COUNTRY_START_CH	1
#define ESP_DEFAULT_COUNTRY_COUNT	11

/* Link IDs: ESP-AT supports 0..4 */
#define ESP_LINK_MAX_ID		4u
#define ESP_LINK_COUNT		(ESP_LINK_MAX_ID + 1u)	/* 5 */

#define ESP_MAX_LINKS		4			/* classic “0..3” sockets (MUX) */
#define ESP_CIPBUF_MAX_LINKS	4
#define ESP_SSL_SNI_MAX		64

#define ESP_CIPBUF_RX_CAP	2048u			/* per-link buffered RX */

/* ------------------------------------------------------------------------- */
/* Sockets                                                                    */
/* ------------------------------------------------------------------------- */

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	typedef SOCKET ESP_SOCKET;
	#define ESP_SOCKET_ERROR	INVALID_SOCKET
	#define ESP_INVALID_SOCKET	INVALID_SOCKET
#else
	typedef int ESP_SOCKET;
	#define ESP_SOCKET_ERROR	-1
	#define ESP_INVALID_SOCKET	-1
#endif

#ifdef _WIN32
	#define ESP_EAGAIN		WSAEWOULDBLOCK
	#define ESP_WOULD_BLOCK		WSAEWOULDBLOCK
	#define ESP_ECONNREFUSED	WSAECONNREFUSED
#else
	#define ESP_EAGAIN		EAGAIN
	#define ESP_WOULD_BLOCK		EWOULDBLOCK
	#define ESP_ECONNREFUSED	ECONNREFUSED
#endif

/* ------------------------------------------------------------------------- */
/* Strings (defined in .c)                                                    */
/* ------------------------------------------------------------------------- */

const char start_up_string[] = "...";
const char at_gmr_string[] = "...";

#define ESP_NUM_FAKE_APS	10
const char * const fake_ap_name[ESP_NUM_FAKE_APS] = {...};
const char * const fake_ap_mac[ESP_NUM_FAKE_APS] = {...};

extern const char default_sntp_server0[];
extern const char default_sntp_server1[];
extern const char default_sntp_server2[];

#define ESP_DEFAULT_TIMEZONE	8

/* ------------------------------------------------------------------------- */
/* Virtual LAN overlay (emulator-to-emulator SoftAP discovery / DHCP)         */
/* ------------------------------------------------------------------------- */

#define CU_ESP_LAN_MCAST_ADDR	"239.255.67.112"
#define CU_ESP_LAN_MCAST_PORT	38626

#define CU_ESP_LAN_MAX_APS	32u
#define CU_ESP_LAN_DHCP_MAX_LEASES	8u

#define CU_ESP_LAN_SSID_MAX	64u
#define CU_ESP_LAN_AP_EXPIRE_MS	3000u

typedef struct{
	uint8	in_use;
	uint8	bssid[6];
	sint8	ssid[CU_ESP_LAN_SSID_MAX];
	uint8	channel;
	sint8	rssi;		/* simulated */
	uint8	enc;		/* 0=open, 2/3/4… */
	uint16	adv_port;	/* sender unicast port */
	struct sockaddr_in adv_addr;
	uint32	last_seen_ms;
}cu_esp_lan_ap_entry_t;

typedef struct{
	uint8	in_use;
	uint8	mac[6];
	uint32	ip_be;		/* IPv4 (network byte order) */
	uint32	expire_ms;
	struct sockaddr_in peer_addr;
}cu_esp_lan_lease_t;

typedef struct{
	/* persistent identity */
	uint8	local_mac[6];		/* generated once, persisted via config */
	uint8	pad0[2];

	/* sockets */
	ESP_SOCKET	mcast_sock;	/* discovery multicast */
	ESP_SOCKET	ucast_sock;	/* per-instance unicast for control/data */
	uint16		ucast_port;
	uint16		pad1;

	/* runtime flags */
	uint8		enable;
	uint8		adv_enable;	/* advertising SoftAP beacons */
	uint8		joined;		/* joined another SoftAP */
	uint8		pad2;

	/* timebase */
	uint32		now_ms;
	uint32		last_adv_ms;

	/* discovered APs */
	cu_esp_lan_ap_entry_t aps[CU_ESP_LAN_MAX_APS];

	/* DHCP (AP-side, /24 only for now) */
	uint8		dhcp_enable_ap;
	uint8		dhcp_enable_sta;
	uint16		pad3;

	uint32		ap_ip_be;	/* from soft_ap_ip */
	uint32		netmask_be;
	uint32		pool_start_be;
	uint32		pool_end_be;
	uint32		dns_ip_be;

	cu_esp_lan_lease_t leases[CU_ESP_LAN_DHCP_MAX_LEASES];

	/* join target (when CWJAP to LAN-discovered AP) */
	struct sockaddr_in join_target_addr;
	uint8	join_target_bssid[6];
	uint8	pad4[2];
}cu_esp_lan_t;

/* ------------------------------------------------------------------------- */
/* ESP state                                                                  */
/* ------------------------------------------------------------------------- */

typedef struct{
	uint32	rx_await_bytes;
	uint32	rx_await_time;

	uint8	cmd_buf[16UL*1024UL];

	uint32	server_timer;
	uint32	server_timeout;
	uint32	wifi_timer;
	uint32	wifi_delay;

	ESP_SOCKET	active_socket;

	sint8	rx_packet[16UL*1024UL];
	uint32	rx_packet_bytes;
	uint8	reset_pin;
	uint8	reset_pin_prev;
	uint8	pad;
	uint8	rf_power;

	uint32	state;
	uint8	flash_dirty;
	uint8	ready;

	auint	emulation_model;	/* 0=disabled, 1=ESP8266, 2=ESP32, 3=ESP32-ETH01 */

	auint	user_input_mode;
	auint	baud_rate;
	auint	baud_divisor;
	auint	baud_divisor_module;
	uint8	write_enabled;
	uint8	read_enabled;
	auint	write_ready_cycle;
	auint	read_ready_cycle;
	auint	unvarnished_end_cycle;
	auint	unvarnished_bytes;
	auint	remaining_send_bytes;
	auint	busy_ready_cycle;

	sint8	write_buf[1024*4];
	sint8	read_buf[1024*4];
	auint	write_buf_pos_in;
	auint	read_buf_pos_in;
	auint	read_buf_pos_out;
	sint8	last_read_byte;

	ESP_SOCKET	socks[ESP_LINK_COUNT];
	auint	proto[ESP_LINK_COUNT];

	/* CIPBUF passive receive */
	uint8	cipbuf_recv_mode;	/* 0=active(+IPD w/data), 1=passive(buffered) */
	uint8	pad_cipbuf0;

	uint8	cipbuf_rx[ESP_MAX_LINKS + 1u][ESP_CIPBUF_RX_CAP];
	uint16	cipbuf_in[ESP_MAX_LINKS + 1u];
	uint16	cipbuf_out[ESP_MAX_LINKS + 1u];
	uint16	cipbuf_len[ESP_MAX_LINKS + 1u];

	/* SSL config storage */
	uint16	ssl_rx_buf_size; /* AT+CIPSSLSIZE */
	uint8	ssl_auth_mode[ESP_MAX_LINKS];
	uint8	ssl_pki_num[ESP_MAX_LINKS];
	uint8	ssl_ca_num[ESP_MAX_LINKS];
	uint16	ssl_keep_alive[ESP_MAX_LINKS];
	sint8	ssl_sni[ESP_MAX_LINKS][ESP_SSL_SNI_MAX];

	/* MDNS config storage */
	uint8	mdns_enable;
	uint8	pad_mdns0;
	uint16	mdns_port;
	sint8	mdns_host[64];
	sint8	mdns_service[64];

	/* RFVDD (emulated supply) */
	uint16	vdd33;

	auint	delay_pos[8];
	auint	delay_len[8];

	auint	last_cycle_tick;
	auint	ip_delay_timer;
	auint	join_delay_timer;

	auint	uart_ucsr0a, uart_ucsr0b, uart_ucsr0c, uart_ubrr0l, uart_ubrr0h, uart_scramble;
	uint8	uart_double_speed, uart_synchronous, uart_data_bits, uart_rx_enabled, uart_tx_enabled;
	uint8	uart_parity, uart_stop_bits;
	auint	uart_baud_bits;
	auint	uart_baud_bits_module;
	auint	uart_baud_bits_module_default;

	uint32	uart_logging;
	uint32	uart_logging_started;
	FILE	*uart_logging_file;
	sint8	uart_logging_fname[64];

	auint	last_plus;
	auint	num_plus;

	uint32	uart_playback;
	uint32	uart_playback_started;
	FILE	*uart_playback_file;
	sint8	uart_playback_fname[64];

	uint32	host_serial_bypass;
	sint8	host_serial_device_name[256];
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	HANDLE	host_serial_port;
#else
	sint32	host_serial_port;
#endif
	uint8	host_serial_enabled;
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	auint	winsock_enabled;
#endif

	uint32	uart_at_state;	/* 0 = AT, 1 = binary mode */
	uint8	baud_bits0, baud_bits1;

	uint32	send_to_socket;
	uint32	cip_mode;

	ESP_SOCKET	listen_socket;
	uint8	tcp_send_buf[4][2048];
	uint32	tcp_seg_id[4];
	ESP_SOCKET	ping_sock[3];

	uint32	protocol[ESP_LINK_COUNT];

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	SOCKADDR_IN	sock_info[ESP_LINK_COUNT];
#else
	struct sockaddr_in	sock_info[ESP_LINK_COUNT];
#endif

#ifdef __EMSCRIPTEN__
	uint32	ws_proxy_enabled;
#endif

	/* Station / WiFi */
	sint8	wifi_name[64];
	sint8	wifi_pass[64];
	sint8	wifi_mac[32];
	sint8	wifi_ip[24];
	uint8	wifi_channel;
	uint8	wifi_mode;
	uint8	wifi_enc;
	sint8	wifi_rssi;
	uint8	wifi_pci_en;
	uint16	wifi_reconn_interval;
	uint8	wifi_listen_interval;
	uint8	wifi_scan_mode;
	uint16	wifi_jap_timeout;
	uint8	wifi_pmf;
	uint8	wps;

	/* Country */
	uint8	country_policy;		/* 0: follow AP, 1: fixed */
	sint8	country_code[4];	/* "US", NUL-terminated */
	uint8	country_start_ch;	/* 1..14 */
	uint8	country_count;		/* 1..14 */

	/* Other interfaces */
	sint8	ethernet_mac[32];
	sint8	ethernet_ip[24];
	sint8	bluetooth_mac[32];
	sint8	bluetooth_ip[24];

	/* SoftAP */
	sint8	soft_ap_name[64];
	sint8	soft_ap_pass[64];
	sint8	soft_ap_mac[32];
	sint8	soft_ap_ip[24];
	uint32	soft_ap_channel;
	uint32	soft_ap_encryption;

	/* SAVETRANSLINK */
	sint8	translink_host[128];
	uint8	translink_proto;
	uint16	translink_port;

	/* Station MAC/IP (AT+CIPSTAMAC / AT+CIPSTA) */
	sint8	station_mac[32];
	sint8	station_ip[24];

	sint8	uzenet_pass[16];

	/* SNTP */
	uint32	sntp_enabled;
	sint32	sntp_timezone;
	sint8	sntp_server[3][48];
	sint8	sntp_lasttime[3][64];

	/* SYS */
	uint8	sysmsg_flags;
	sint32	sleep_mode;
	uint16	adc;

	/* GPIO */
	uint8	gpio_mode[ESP_GPIO_PIN_COUNT];
	uint8	gpio_pullup[ESP_GPIO_PIN_COUNT];
	uint8	gpio_dir[ESP_GPIO_PIN_COUNT];
	uint8	gpio_level[ESP_GPIO_PIN_COUNT];

	/* WeChat */
	uint8	wechat_enable;
	sint8	wechat_number[32];
	uint32	wechat_type;
	uint32	wechat_time;

	/* Virtual LAN overlay */
	cu_esp_lan_t	lan;

	/* DNS config (for AT+CIPDNS) */
	uint8	dns_enable;
	uint8	pad_dns0;
	sint8	dns_server[3][48];

	/* Server max conn (AT+CIPSERVERMAXCONN) */
	uint8	server_max_conn;
	uint8	pad_srv0;

	/* CIPCHECKSEQ storage */
	uint8	cipcheckseq;
	uint8	pad_seq0;

}cu_state_esp_t;

/* ------------------------------------------------------------------------- */
/* Core API                                                                   */
/* ------------------------------------------------------------------------- */

void	cu_esp_reset(auint cycle);
void	cu_esp_send(auint data, auint cycle);
auint	cu_esp_recv(auint cycle);

cu_state_esp_t* cu_esp_get_state(void);

void	cu_esp_clear_at_command(void);
void	cu_esp_reset_pin(uint8 state, auint cycle);

void	cu_esp_uzebox_write(uint8 val, auint cycle);
auint	cu_esp_uzebox_read(auint cycle);
void	cu_esp_uzebox_modify(auint port, auint val, auint cycle);
auint	cu_esp_uzebox_read_ready(auint cycle);
auint	cu_esp_uzebox_write_ready(auint cycle);

void	cu_esp_reset_network(void);

auint	cu_esp_verify_mac_string(auint pos);

void	cu_esp_external_write(uint8 val);
void	cu_esp_external_read(void);

auint	cu_esp_net_last_error(void);
sint32	cu_esp_net_connect(sint8 *hostname, uint32 sock, uint32 port, uint32 type);
sint32	cu_esp_net_send(uint32 sock, sint8 *buf, sint32 len, sint32 flags);
sint32	cu_esp_net_recv(uint32 sock, sint8 *buf, sint32 len, sint32 flags);
void	cu_esp_net_send_unvarnished(sint8 *buf, auint len);

auint	cu_esp_atoi(char *str);
sint32	cu_esp_get_last_error(void);

sint32	cu_esp_init_sockets(void);
void	cu_esp_net_cleanup(void);
void	cu_esp_close_socket(uint32 sock);

void	cu_esp_reset_uart(void);
void	cu_esp_update(void);

void	cu_esp_txi(sint32 i);
void	cu_esp_txp(const char *s);
void	cu_esp_txl(const char *s, auint len);
void	cu_esp_txp_ok(void);
void	cu_esp_txp_error(void);

void	cu_esp_at_txp_bad_command(void); /* optional alias; you can route to cu_esp_at_bad_command */
void	cu_esp_timed_stall(auint cycles);
auint	cu_esp_update_timer_counts(auint cycle);
sint32	cu_esp_process_ipd(void);

void	cu_esp_save_config(void);
auint	cu_esp_load_config(void);
void	cu_esp_process_at(sint8 *cmd_buf);

/* ------------------------------------------------------------------------- */
/* AT command handlers                                                        */
/* ------------------------------------------------------------------------- */

void	cu_esp_at(void);
void	cu_esp_at_ate(sint8 *cmd_buf);
void	cu_esp_at_rst(void);
void	cu_esp_at_gmr(void);
void	cu_esp_at_ipr(sint8 *cmd_buf);
void	cu_esp_at_gslp(sint8 *cmd_buf);
void	cu_esp_at_wps(sint8 *cmd_buf);
void	cu_esp_at_rfpower(sint8 *cmd_buf);
void	cu_esp_at_rfvdd(sint8 *cmd_buf);
void	cu_esp_at_wakeupgpio(sint8 *cmd_buf);
void	cu_esp_at_mdns(sint8 *cmd_buf);
void	cu_esp_at_savetranslink(sint8 *cmd_buf);

void	cu_esp_at_ciobaud(sint8 *cmd_buf);
void	cu_esp_at_cifsr(sint8 *cmd_buf);
void	cu_esp_at_ciupdate(sint8 *cmd_buf);

void	cu_esp_at_cwmode(sint8 *cmd_buf);
void	cu_esp_at_cwjap(sint8 *cmd_buf);
void	cu_esp_at_cwlap(sint8 *cmd_buf);
void	cu_esp_at_cwlapopt(sint8 *cmd_buf);
void	cu_esp_at_cwqap(sint8 *cmd_buf);
void	cu_esp_at_cwsap(sint8 *cmd_buf);
void	cu_esp_at_cwlif(sint8 *cmd_buf);
void	cu_esp_at_cwdhcp(sint8 *cmd_buf);
void	cu_esp_at_cwdhcps(sint8 *cmd_buf);
void	cu_esp_at_cwhostname(sint8 *cmd_buf);
void	cu_esp_at_cwstartdiscover(sint8 *cmd_buf);
void	cu_esp_at_cwstopdiscover(sint8 *cmd_buf);
void	cu_esp_at_cwcountry(sint8 *cmd_buf);

void	cu_esp_at_cipstamac(sint8 *cmd_buf);
void	cu_esp_at_cipapmac(sint8 *cmd_buf);
void	cu_esp_at_cipsta(sint8 *cmd_buf);
void	cu_esp_at_cipap(sint8 *cmd_buf);
void	cu_esp_at_cipstatus(sint8 *cmd_buf);
void	cu_esp_at_cipstart(sint8 *cmd_buf);
void	cu_esp_at_cipsend(sint8 *cmd_buf);
void	cu_esp_at_cipclose(sint8 *cmd_buf);
void	cu_esp_at_cipmux(sint8 *cmd_buf);
void	cu_esp_at_cipserver(sint8 *cmd_buf);
void	cu_esp_at_cipmode(sint8 *cmd_buf);
void	cu_esp_at_cipsto(sint8 *cmd_buf);

void	cu_esp_at_cipsslconf(sint8 *cmd_buf);
void	cu_esp_at_cipsslsize(sint8 *cmd_buf);

void	cu_esp_at_cipservermaxconn(sint8 *cmd_buf);
void	cu_esp_at_cipdinfo(sint8 *cmd_buf);

void	cu_esp_at_cipdns(sint8 *cmd_buf);
void	cu_esp_at_cipdomain(sint8 *cmd_buf);

void	cu_esp_at_cipbufreset(sint8 *cmd_buf);
void	cu_esp_at_cipcheckseq(sint8 *cmd_buf);
void	cu_esp_at_cipbufstatus(sint8 *cmd_buf);
void	cu_esp_at_cipsendbuf(sint8 *cmd_buf);
void	cu_esp_at_cipsendex(sint8 *cmd_buf);

void	cu_esp_at_ciprecvmode(sint8 *cmd_buf);
void	cu_esp_at_ciprecvlen(sint8 *cmd_buf);
void	cu_esp_at_ciprecvdata(sint8 *cmd_buf);

void	cu_esp_at_cipbufrecvmode(sint8 *cmd_buf);
void	cu_esp_at_cipbufrecvlen(sint8 *cmd_buf);
void	cu_esp_at_cipbufrecvdata(sint8 *cmd_buf);

void	cu_esp_at_cipsntptime(sint8 *cmd_buf);
void	cu_esp_at_cipsntpcfg(sint8 *cmd_buf);

void	cu_esp_at_uart(sint8 *cmd_buf);
void	cu_esp_at_uart_cur(sint8 *cmd_buf);

void	cu_esp_at_restore(sint8 *cmd_buf);
void	cu_esp_at_ping(sint8 *cmd_buf);
void	cu_esp_at_cwautoconn(sint8 *cmd_buf);
void	cu_esp_at_cwstartsmart(sint8 *cmd_buf);
void	cu_esp_at_cwstopsmart(sint8 *cmd_buf);

void	cu_esp_at_bad_command(void);
void	cu_esp_at_debug(sint8 *cmd_buf);

/* ------------------------------------------------------------------------- */
/* Misc / persistence hooks                                                   */
/* ------------------------------------------------------------------------- */

void	cu_esp_reset_factory(void);
void	cu_esp_save_translink(void);
void	cu_esp_save_uart(void);
void	cu_esp_save_station_mac(void);
void	cu_esp_save_station_ip(void);
void	cu_esp_save_soft_ap_mac(void);
void	cu_esp_save_soft_ap_ip(void);
void	cu_esp_save_soft_ap_credentials(void);
void	cu_esp_save_dhcp(void);
void	cu_esp_save_mode(void);
void	cu_esp_save_wifi_credentials(void);
void	cu_esp_save_auto_conn(void);

/* ------------------------------------------------------------------------- */
/* Ping helpers                                                               */
/* ------------------------------------------------------------------------- */

sint16	ping_icmp_raw(const char *host, sint16 timeout_ms);
sint16	ping_udp(const char *host, sint16 timeout_ms);
sint16	ping_tcp(const char *host, sint16 timeout_ms);

uint16	cu_esp_checksum_oc(void *b, sint32 len);

/* ------------------------------------------------------------------------- */
/* Host serial passthrough                                                    */
/* ------------------------------------------------------------------------- */

sint32	cu_esp_host_serial_start(void);
void	cu_esp_host_serial_end(void);
void	cu_esp_host_serial_write(uint8 c);
uint8	cu_esp_host_serial_read(void);
auint	cu_esp_host_serial_rx_bytes_ready(void);

auint	cu_esp_get_time_seconds(void);

/* ------------------------------------------------------------------------- */
/* SYS commands                                                               */
/* ------------------------------------------------------------------------- */

void	cu_esp_at_sysmsg(sint8 *cmd_buf);
void	cu_esp_at_sysadc(sint8 *cmd_buf);
void	cu_esp_at_sysram(sint8 *cmd_buf);
void	cu_esp_at_sysgpiowrite(sint8 *cmd_buf);
void	cu_esp_at_sysgpioread(sint8 *cmd_buf);
void	cu_esp_at_sysiogetcfg(sint8 *cmd_buf);
void	cu_esp_at_sysiosetcfg(sint8 *cmd_buf);

/* ------------------------------------------------------------------------- */
/* Async DNS/connect/ping (host-side worker thread)                           */
/* ------------------------------------------------------------------------- */

void	cu_esp_net_tick(void);

auint	cu_esp_net_link_state(uint32 sock);
auint	cu_esp_net_link_take_connected(uint32 sock);
auint	cu_esp_net_link_take_error(uint32 sock, sint32 *err_out);

sint32	cu_esp_ping_async_start(const char *host, sint16 timeout_ms);
sint32	cu_esp_ping_async_poll(sint16 *rtt_ms);

#define CU_ESP_LS_IDLE		0
#define CU_ESP_LS_DNS		1
#define CU_ESP_LS_CONNECT	2
#define CU_ESP_LS_DELAY		3
#define CU_ESP_LS_TLS		4
#define CU_ESP_LS_OPEN		5
#define CU_ESP_LS_ERROR		6

/* ------------------------------------------------------------------------- */
/* Virtual LAN overlay                                                        */
/* ------------------------------------------------------------------------- */

void	cu_esp_lan_init(cu_state_esp_t *es);
void	cu_esp_lan_shutdown(cu_state_esp_t *es);
void	cu_esp_lan_tick(cu_state_esp_t *es, uint32 now_ms);

void	cu_esp_lan_on_cwmode_change(cu_state_esp_t *es);
void	cu_esp_lan_on_softap_change(cu_state_esp_t *es);
void	cu_esp_lan_on_station_change(cu_state_esp_t *es);

uint32	cu_esp_lan_cwlap_emit(cu_state_esp_t *es);

#endif /* CU_ESP_H */
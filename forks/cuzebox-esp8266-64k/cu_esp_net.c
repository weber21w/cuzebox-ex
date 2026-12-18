/*
 *  ESP8266 peripheral Network/Host Serial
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

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <openssl/x509v3.h>

#ifndef __EMSCRIPTEN__
	#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
		#include <winsock2.h>
		#include <ws2tcpip.h>
		#include <windows.h>
		#include <iphlpapi.h>
		#include <icmpapi.h>
		/* MSVC convenience; MinGW typically uses -liphlpapi */
		#if defined(_MSC_VER)
			#pragma comment(lib, "iphlpapi.lib")
			#pragma comment(lib, "ws2_32.lib")
		#endif
	#else
		#include <pthread.h>
		#include <sys/time.h>
		#include <unistd.h>
		#include <errno.h>
		#include <fcntl.h>
		#include <sys/ioctl.h>
		#include <sys/socket.h>
		#include <netdb.h>
		#include <arpa/inet.h>
		#include <netinet/in.h>
		#include <netinet/ip.h>
		#include <netinet/ip_icmp.h>
	#endif
#endif

#if defined(ENABLE_OPENSSL) && !defined(__EMSCRIPTEN__)
	#include <openssl/ssl.h>
	#include <openssl/err.h>
#endif

/* ------------------------------------------------------------------------- */
/* Time                                                                       */
/* ------------------------------------------------------------------------- */

static uint32 cu_esp_now_ms(){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	return (uint32)GetTickCount();
#else
	struct timeval tv;
	gettimeofday(&tv, NULL);
	return (uint32)(tv.tv_sec * 1000u + (uint32)(tv.tv_usec / 1000u));
#endif
}

/* ------------------------------------------------------------------------- */
/* Ping (hybrid)                                                              */
/* ------------------------------------------------------------------------- */

/*
 * Windows: use IcmpSendEcho() (no admin, no raw sockets).
 * POSIX: try raw ICMP once; if unavailable, fall back to TCP connect RTT.
 *
 * Note: ICMP can be blocked; if ICMP fails at runtime we fall back to TCP RTT.
 */

typedef enum{
	CU_PING_NONE = 0,
	CU_PING_ICMP_WIN,
	CU_PING_ICMP_RAW,
	CU_PING_TCP_ONLY,
}cu_ping_mode_t;

static cu_ping_mode_t g_ping_mode = CU_PING_NONE;

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
static HANDLE g_ping_icmp_h = NULL;
#else
static ESP_SOCKET g_ping_icmp_sock = ESP_INVALID_SOCKET;
static uint16 g_ping_seq = 1;
#endif

static void cu_ping_shutdown(void){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	if(g_ping_icmp_h){
		IcmpCloseHandle(g_ping_icmp_h);
		g_ping_icmp_h = NULL;
	}
#else
	if(g_ping_icmp_sock != ESP_INVALID_SOCKET && g_ping_icmp_sock != ESP_SOCKET_ERROR){
		close(g_ping_icmp_sock);
		g_ping_icmp_sock = ESP_INVALID_SOCKET;
	}
#endif
	g_ping_mode = CU_PING_NONE;
}

static sint16 ping_tcp(const char *host, sint16 timeout_ms);
static sint16 ping_icmp(const char *host, sint16 timeout_ms);

static sint16 cu_ping_best(const char *host, sint16 timeout_ms){
	sint16 rtt;

	/* prefer ICMP if available */
	if(g_ping_mode == CU_PING_ICMP_WIN || g_ping_mode == CU_PING_ICMP_RAW){
		rtt = ping_icmp(host, timeout_ms);
		if(rtt >= 0)
			return rtt;
		/* ICMP blocked? fall back */
	}

	return ping_tcp(host, timeout_ms);
}


/* ------------------------------------------------------------------------- */
/* Async worker                                                               */
/* ------------------------------------------------------------------------- */

#ifndef __EMSCRIPTEN__

#define CU_ESP_ASYNC_QSZ	32
#define CU_ESP_HOST_MAX		128

#define CU_JOB_NONE		0
#define CU_JOB_CONNECT		1
#define CU_JOB_PING		2

#define CU_EVT_NONE		0
#define CU_EVT_CONNECT_DONE	1
#define CU_EVT_PING_DONE	2

typedef struct{
	uint8	kind;
	uint8	sock;
	uint16	pad;
	uint32	port;
	uint32	type;
	sint16	timeout_ms;
	uint16	pad2;
	char	host[CU_ESP_HOST_MAX];
}cu_async_job_t;

typedef struct{
	uint8	kind;
	uint8	sock;
	uint16	pad;
	uint32	type;
	sint32	err;
	sint16	rtt_ms;
	uint16	pad2;
	uint32	ready_ms;
	ESP_SOCKET	new_sock;
}cu_async_evt_t;

static volatile uint8 g_async_run = 0;

static cu_async_job_t g_jobs[CU_ESP_ASYNC_QSZ];
static uint32 g_job_r = 0;
static uint32 g_job_w = 0;

static cu_async_evt_t g_evts[CU_ESP_ASYNC_QSZ];
static uint32 g_evt_r = 0;
static uint32 g_evt_w = 0;

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
static HANDLE g_async_thread = NULL;
static HANDLE g_async_event = NULL;
static CRITICAL_SECTION g_async_cs;
#else
static pthread_t g_async_thread;
static pthread_mutex_t g_async_mtx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_async_cv = PTHREAD_COND_INITIALIZER;
#endif

static auint cu_q_full(uint32 r, uint32 w){
	return (((w + 1u) % CU_ESP_ASYNC_QSZ) == r) ? 1u : 0u;
}

static auint cu_q_empty(uint32 r, uint32 w){
	return (r == w) ? 1u : 0u;
}

static void cu_async_lock(void){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	EnterCriticalSection(&g_async_cs);
#else
	pthread_mutex_lock(&g_async_mtx);
#endif
}

static void cu_async_unlock(void){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	LeaveCriticalSection(&g_async_cs);
#else
	pthread_mutex_unlock(&g_async_mtx);
#endif
}

static void cu_async_wake(void){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	if(g_async_event)
		SetEvent(g_async_event);
#else
	pthread_cond_signal(&g_async_cv);
#endif
}

static auint cu_push_job(const cu_async_job_t *j){
	auint ok = 0;
	cu_async_lock();
	if(!cu_q_full(g_job_r, g_job_w)){
		g_jobs[g_job_w] = *j;
		g_job_w = (g_job_w + 1u) % CU_ESP_ASYNC_QSZ;
		ok = 1;
	}
	cu_async_unlock();
	if(ok)
		cu_async_wake();
	return ok;
}

static auint cu_pop_job(cu_async_job_t *j){
	auint ok = 0;
	cu_async_lock();
	if(!cu_q_empty(g_job_r, g_job_w)){
		*j = g_jobs[g_job_r];
		g_job_r = (g_job_r + 1u) % CU_ESP_ASYNC_QSZ;
		ok = 1;
	}
	cu_async_unlock();
	return ok;
}

static auint cu_push_evt(const cu_async_evt_t *e){
	auint ok = 0;
	cu_async_lock();
	if(!cu_q_full(g_evt_r, g_evt_w)){
		g_evts[g_evt_w] = *e;
		g_evt_w = (g_evt_w + 1u) % CU_ESP_ASYNC_QSZ;
		ok = 1;
	}
	cu_async_unlock();
	return ok;
}

static auint cu_pop_evt(cu_async_evt_t *e){
	auint ok = 0;
	cu_async_lock();
	if(!cu_q_empty(g_evt_r, g_evt_w)){
		*e = g_evts[g_evt_r];
		g_evt_r = (g_evt_r + 1u) % CU_ESP_ASYNC_QSZ;
		ok = 1;
	}
	cu_async_unlock();
	return ok;
}

/* ------------------------------------------------------------------------- */
/* Socket helpers                                                             */
/* ------------------------------------------------------------------------- */

static void cu_sock_set_nonblocking(ESP_SOCKET s){
	auint block_mode = 1;
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	ioctlsocket(s, FIONBIO, (u_long *)&block_mode);
#else
	ioctl(s, FIONBIO, &block_mode);
#endif
}

static sint32 cu_sock_connect_timeout(ESP_SOCKET s, const struct sockaddr *sa, socklen_t salen, sint32 timeout_ms){
	sint32 rc;

	cu_sock_set_nonblocking(s);

	rc = connect(s, sa, salen);
	if(rc == 0)
		return 0;

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	{
		sint32 e = WSAGetLastError();
		if(e != WSAEWOULDBLOCK && e != WSAEINPROGRESS && e != WSAEALREADY)
			return -e;
	}
#else
	if(errno != EINPROGRESS && errno != EALREADY)
		return -errno;
#endif

	if(timeout_ms <= 0)
		timeout_ms = 5000;

	fd_set wfds;
	struct timeval tv;

	FD_ZERO(&wfds);
	FD_SET(s, &wfds);

	tv.tv_sec = (long)(timeout_ms / 1000);
	tv.tv_usec = (long)((timeout_ms % 1000) * 1000);

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	rc = select(0, NULL, &wfds, NULL, &tv);
#else
	rc = select((int)(s + 1), NULL, &wfds, NULL, &tv);
#endif
	if(rc <= 0)
		return -1;

	{
		int soerr = 0;
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
		int slen = sizeof(soerr);
		getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&soerr, &slen);
#else
		socklen_t slen = sizeof(soerr);
		getsockopt(s, SOL_SOCKET, SO_ERROR, &soerr, &slen);
#endif
		if(soerr != 0)
			return -soerr;
	}

	return 0;
}

/* ------------------------------------------------------------------------- */
/* Worker job handlers                                                        */
/* ------------------------------------------------------------------------- */

static void cu_worker_do_connect(const cu_async_job_t *j){
	cu_async_evt_t e;
	memset(&e, 0, sizeof(e));
	e.kind = CU_EVT_CONNECT_DONE;
	e.sock = j->sock;
	e.type = j->type;
	e.new_sock = ESP_INVALID_SOCKET;

	/* add a little realism: even instant connects take time on a real ESP */
	{
		uint32 now = cu_esp_now_ms();
		uint32 jitter = 50u + (uint32)(rand() % 200);
		e.ready_ms = now + jitter;
	}

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)

	/* keep your existing winsock init in cu_esp_init_sockets(); */
	struct addrinfo hints;
	struct addrinfo *res = NULL;
	char portbuf[16];
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = (j->type & ESP_PROTO_UDP) ? SOCK_DGRAM : SOCK_STREAM;
	hints.ai_protocol = (j->type & ESP_PROTO_UDP) ? IPPROTO_UDP : IPPROTO_TCP;

	sprintf(portbuf, "%u", (unsigned int)j->port);

	if(getaddrinfo(j->host, portbuf, &hints, &res) != 0 || res == NULL){
		e.err = -2;
		cu_push_evt(&e);
		return;
	}

	for(struct addrinfo *p = res; p; p = p->ai_next){
		ESP_SOCKET s = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
		if(s == ESP_INVALID_SOCKET)
			continue;

		if(cu_sock_connect_timeout(s, (const struct sockaddr *)p->ai_addr, (socklen_t)p->ai_addrlen, j->timeout_ms) == 0){
			/* TCP options */
			if(!(j->type & ESP_PROTO_UDP)){
				int one = 1;
				setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (char *)&one, sizeof(one));
			}
			e.new_sock = s;
			e.err = 0;
			break;
		}

		closesocket(s);
	}

	freeaddrinfo(res);

#else /* POSIX */

	struct addrinfo hints;
	struct addrinfo *res = NULL;
	char portbuf[16];

	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = (j->type & ESP_PROTO_UDP) ? SOCK_DGRAM : SOCK_STREAM;
	hints.ai_protocol = (j->type & ESP_PROTO_UDP) ? IPPROTO_UDP : IPPROTO_TCP;

	sprintf(portbuf, "%u", (unsigned int)j->port);

	if(getaddrinfo(j->host, portbuf, &hints, &res) != 0 || res == NULL){
		e.err = -2;
		cu_push_evt(&e);
		return;
	}

	for(struct addrinfo *p = res; p; p = p->ai_next){
		ESP_SOCKET s = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
		if(s < 0)
			continue;

		if(cu_sock_connect_timeout(s, (const struct sockaddr *)p->ai_addr, (socklen_t)p->ai_addrlen, j->timeout_ms) == 0){
			if(!(j->type & ESP_PROTO_UDP)){
				int one = 1;
				setsockopt(s, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
			}
			e.new_sock = s;
			e.err = 0;
			break;
		}

		close(s);
	}

	freeaddrinfo(res);

#endif

	if(e.new_sock == ESP_INVALID_SOCKET && e.err == 0)
		e.err = -1;

	cu_push_evt(&e);
}

static void cu_worker_do_ping(const cu_async_job_t *j){
	cu_async_evt_t e;
	memset(&e, 0, sizeof(e));
	e.kind = CU_EVT_PING_DONE;
	e.sock = 0;
	e.type = 0;
	e.err = 0;
	e.rtt_ms = -1;

	/* hybrid: ICMP if possible, else TCP connect RTT */
	e.rtt_ms = cu_ping_best(j->host, j->timeout_ms);

	if(e.rtt_ms < 0)
		e.err = -1;

	/* add a little output realism */
	e.ready_ms = cu_esp_now_ms() + (50u + (uint32)(rand() % 200u));

	cu_push_evt(&e);
}

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
static DWORD WINAPI cu_async_thread_main(LPVOID p){
	(void)p;
	while(g_async_run){
		WaitForSingleObject(g_async_event, INFINITE);
		if(!g_async_run)
			break;

		for(;;){
			cu_async_job_t j;
			if(!cu_pop_job(&j))
				break;

			if(j.kind == CU_JOB_CONNECT)
				cu_worker_do_connect(&j);
			else if(j.kind == CU_JOB_PING)
				cu_worker_do_ping(&j);
		}

		ResetEvent(g_async_event);
	}
	return 0;
}
#else
static void *cu_async_thread_main(void *p){
	(void)p;
	while(g_async_run){
		cu_async_job_t j;

		pthread_mutex_lock(&g_async_mtx);
		while(g_async_run && cu_q_empty(g_job_r, g_job_w))
			pthread_cond_wait(&g_async_cv, &g_async_mtx);
		pthread_mutex_unlock(&g_async_mtx);

		if(!g_async_run)
			break;

		while(cu_pop_job(&j)){
			if(j.kind == CU_JOB_CONNECT)
				cu_worker_do_connect(&j);
			else if(j.kind == CU_JOB_PING)
				cu_worker_do_ping(&j);
		}
	}
	return NULL;
}
#endif

static void cu_async_start_once(void){
	if(g_async_run)
		return;

	g_async_run = 1;

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	InitializeCriticalSection(&g_async_cs);
	g_async_event = CreateEvent(NULL, TRUE, FALSE, NULL); /* manual reset */
	g_async_thread = CreateThread(NULL, 0, cu_async_thread_main, NULL, 0, NULL);
#else
	pthread_create(&g_async_thread, NULL, cu_async_thread_main, NULL);
#endif
}

static void cu_async_stop(void){
	if(!g_async_run)
		return;

	g_async_run = 0;
	cu_async_wake();

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	if(g_async_event)
		SetEvent(g_async_event);
	if(g_async_thread){
		WaitForSingleObject(g_async_thread, INFINITE);
		CloseHandle(g_async_thread);
		g_async_thread = NULL;
	}
	if(g_async_event){
		CloseHandle(g_async_event);
		g_async_event = NULL;
	}
	DeleteCriticalSection(&g_async_cs);
#else
	pthread_join(g_async_thread, NULL);
#endif
}

#endif /* !__EMSCRIPTEN__ */

/* ------------------------------------------------------------------------- */
/* Link state + TLS                                                           */
/* ------------------------------------------------------------------------- */

static uint8 g_link_state[ESP_MAX_LINKS];
static sint32 g_link_err[ESP_MAX_LINKS];
static uint8 g_link_notice_ok[ESP_MAX_LINKS];
static uint8 g_link_notice_err[ESP_MAX_LINKS];

static uint32 g_link_ready_ms[ESP_MAX_LINKS];
static ESP_SOCKET g_link_pending_sock[ESP_MAX_LINKS];
static uint32 g_link_type[ESP_MAX_LINKS];
static uint32 g_link_port[ESP_MAX_LINKS];
static char g_link_host[ESP_MAX_LINKS][CU_ESP_HOST_MAX];

static uint8 g_ping_pending = 0;
static uint8 g_ping_ready = 0;
static sint16 g_ping_rtt = -1;
static sint32 g_ping_err = 0;
static uint32 g_ping_ready_ms = 0;

#if defined(ENABLE_OPENSSL) && !defined(__EMSCRIPTEN__)
static SSL_CTX *g_tls_ctx = NULL;
static SSL *g_tls_ssl[ESP_MAX_LINKS];

static sint32 cu_tls_ctx_init(void){
	if(g_tls_ctx)
		return 0;

	SSL_library_init();
	SSL_load_error_strings();
	OpenSSL_add_all_algorithms();

	g_tls_ctx = SSL_CTX_new(TLS_client_method());
	if(!g_tls_ctx)
		return -1;

	/* emulate ESP AT default: typically no strict validation unless configured */
	SSL_CTX_set_verify(g_tls_ctx, SSL_VERIFY_NONE, NULL);
	SSL_CTX_set_default_verify_paths(g_tls_ctx);

	return 0;
}

#if defined(ENABLE_OPENSSL) && !defined(__EMSCRIPTEN__)
static sint32 cu_ssl_to_sock_error(uint32 sock, int rc){
	int e = SSL_get_error(g_tls_ssl[sock], rc);

	if(e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE){
		/* emulate nonblocking socket would-block */
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
		WSASetLastError(WSAEWOULDBLOCK);
#else
		errno = EWOULDBLOCK;
#endif
		return ESP_SOCKET_ERROR;
	}

	if(e == SSL_ERROR_ZERO_RETURN){
		/* clean TLS close */
		return 0;
	}

	/* real TLS error */
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	WSASetLastError(WSAECONNRESET);
#else
	errno = ECONNRESET;
#endif
	return ESP_SOCKET_ERROR;
}
#endif

static int cu_host_is_ip4(const char *s){
	struct in_addr a;
	return (s && inet_pton(AF_INET, s, &a) == 1) ? 1 : 0;
}


static sint32 cu_tls_step(uint32 sock){
	if(cu_tls_ctx_init() != 0)
		return -1;

	if(!g_tls_ssl[sock]){
		g_tls_ssl[sock] = SSL_new(g_tls_ctx);
		if(!g_tls_ssl[sock])
			return -2;

		SSL_set_connect_state(g_tls_ssl[sock]);
		SSL_set_fd(g_tls_ssl[sock], (int)g_link_pending_sock[sock]);

		/* SNI */
		if(g_link_host[sock][0] && !cu_host_is_ip4(g_link_host[sock]))
			SSL_set_tlsext_host_name(g_tls_ssl[sock], g_link_host[sock]);

	}

	{
		int rc = SSL_connect(g_tls_ssl[sock]);
		if(rc == 1)
			return 0;

		int e = SSL_get_error(g_tls_ssl[sock], rc);
		if(e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE)
			return 1;

		return -3;
	}
}
#endif

sint32 cu_esp_init_sockets(){
#ifndef __EMSCRIPTEN__
	cu_async_start_once();
#endif

	if(!esp_state.emulation_model)
		return 0;


#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	if(!esp_state.winsock_enabled){ /* this only needs to be done once per program run */
		esp_state.winsock_enabled = 1;
		WSADATA WSAData;
		if(WSAStartup(MAKEWORD(2,2),&WSAData)){
			print_message("ESP ERROR: Failed for Winsock 2.2 reverting to 1.1\n");
			if(WSAStartup(MAKEWORD(1,1),&WSAData)){
				print_message("ESP ERROR: Failed on WSAStartup(): %d",cu_esp_get_last_error());
				return ESP_SOCKET_ERROR;
			}
		}
	}
#endif

	esp_state.ping_sock[0] = esp_state.ping_sock[1] = esp_state.ping_sock[2] = ESP_SOCKET_ERROR;//these are created on demand

	/* ping backend init (once per reset; closes any previous handles/sockets) */
	esp_state.ping_sock[0] = esp_state.ping_sock[1] = esp_state.ping_sock[2] = ESP_SOCKET_ERROR;
	cu_ping_shutdown();

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	/*
	 * Reliable Windows ping without admin:
	 *	IcmpSendEcho() via iphlpapi.dll, not raw sockets.
	 * Link note (MinGW): add -liphlpapi
	 */
	g_ping_icmp_h = IcmpCreateFile();
	if(g_ping_icmp_h && g_ping_icmp_h != INVALID_HANDLE_VALUE){
		g_ping_mode = CU_PING_ICMP_WIN;
		esp_state.ping_sock[0] = (ESP_SOCKET)1; /* sentinel: ICMP available */
	}else{
		g_ping_icmp_h = NULL;
		g_ping_mode = CU_PING_TCP_ONLY;
		esp_state.ping_sock[2] = (ESP_SOCKET)1; /* sentinel: TCP fallback */
	}
#else
	/*
	 * POSIX raw ICMP requires root/cap_net_raw on Linux:
	 *	sudo setcap cap_net_raw+ep ./cuzebox
	 */
	g_ping_icmp_sock = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
	if(g_ping_icmp_sock != ESP_INVALID_SOCKET && g_ping_icmp_sock != ESP_SOCKET_ERROR){
		g_ping_mode = CU_PING_ICMP_RAW;
		esp_state.ping_sock[0] = g_ping_icmp_sock;
	}else{
		g_ping_icmp_sock = ESP_INVALID_SOCKET;
		g_ping_mode = CU_PING_TCP_ONLY;
		esp_state.ping_sock[2] = (ESP_SOCKET)1; /* sentinel: TCP fallback */
	}
#endif

	return 0;
}


void cu_esp_reset_network(){
	if(!esp_state.emulation_model)
		return;

	cu_esp_init_sockets(); /* prepare sockets, if necessary(winsock) */
	for(sint32 i=0;i<4;i++){
		esp_state.socks[i] = ESP_INVALID_SOCKET;
		esp_state.proto[i] = ESP_INVALID_SOCKET;
	}

	srand((unsigned int)cu_esp_get_time_seconds());
	esp_state.ip_delay_timer = ESP_AT_IP_DELAY+((rand()%500)*ESP_AT_MS_DELAY);
}


uint16 cu_esp_checksum_oc(void *b, sint32 len){ /* Standard 1s complement checksum */
	sint16 *buf = b;
	uint32 sum=0;
	uint16 result;
	for(sum=0;len>1;len-=2)
		sum += *buf++;
	if(len==1)
		sum += *(unsigned char*)buf;
	sum = (sum >> 16) + (sum & 0xFFFF);
	sum += (sum >> 16);
	result = ~sum;
	return result;
}

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
//HACK, this function is only available if #define WINVER 0x6000 or greater?!
//just throw it in for now...
int inet_pton(int af, const char *src, void *dst)
{
  struct sockaddr_storage ss;
  int size = sizeof(ss);
  char src_copy[INET6_ADDRSTRLEN+1];

  ZeroMemory(&ss, sizeof(ss));
  /* stupid non-const API */
  strncpy (src_copy, src, INET6_ADDRSTRLEN+1);
  src_copy[INET6_ADDRSTRLEN] = 0;

  if(WSAStringToAddress(src_copy, af, NULL, (struct sockaddr *)&ss, &size) == 0){
    switch(af){
      case AF_INET:
    *(struct in_addr *)dst = ((struct sockaddr_in *)&ss)->sin_addr;
    return 1;
      case AF_INET6:
    *(struct in6_addr *)dst = ((struct sockaddr_in6 *)&ss)->sin6_addr;
    return 1;
    }
  }
  return 0;
} 
#endif


/* ------------------------------------------------------------------------- */
/* CIPSERVER (listen/accept)                                                  */
/* ------------------------------------------------------------------------- */

static ESP_SOCKET g_srv_sock = ESP_INVALID_SOCKET;
static uint32 g_srv_port = 0;
static uint8 g_srv_enabled = 0;

static void cu_srv_close(void){
	if(g_srv_sock != ESP_INVALID_SOCKET && g_srv_sock != ESP_SOCKET_ERROR){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
		closesocket(g_srv_sock);
#else
		close(g_srv_sock);
#endif
	}
	g_srv_sock = ESP_INVALID_SOCKET;
	g_srv_port = 0;
	g_srv_enabled = 0;
}

static void cu_srv_accept_tick(void){
	if(!g_srv_enabled)
		return;

	for(;;){
		struct sockaddr_in peer;
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
		int plen = (int)sizeof(peer);
#else
		socklen_t plen = (socklen_t)sizeof(peer);
#endif
		ESP_SOCKET cs = accept(g_srv_sock, (struct sockaddr *)&peer, &plen);
		if(cs == ESP_INVALID_SOCKET || cs == ESP_SOCKET_ERROR){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
			int e = WSAGetLastError();
			if(e == WSAEWOULDBLOCK || e == WSAEINPROGRESS)
				break;
#else
			if(errno == EWOULDBLOCK || errno == EAGAIN)
				break;
#endif
			break;
		}

		/* Find a free link slot */
		uint32 slot = ESP_MAX_LINKS;
		for(uint32 i=0; i<ESP_MAX_LINKS; i++){
			if(esp_state.socks[i] == ESP_INVALID_SOCKET && g_link_state[i] == CU_ESP_LS_IDLE){
				slot = i;
				break;
			}
		}

		if(slot >= ESP_MAX_LINKS){
			/* No free slots -> drop */
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
			closesocket(cs);
#else
			close(cs);
#endif
			continue;
		}

		/* Put the accepted socket into the link slot */
		cu_sock_set_nonblocking(cs);
		esp_state.socks[slot] = cs;
		esp_state.proto[slot] = ESP_PROTO_TCP;

		g_link_state[slot] = CU_ESP_LS_OPEN;
		g_link_notice_ok[slot] = 1;
	}
}

void cu_esp_net_tick(void){

	/* consume worker completions */
#ifndef __EMSCRIPTEN__
	{
		cu_async_evt_t e;
		while(cu_pop_evt(&e)){
			if(e.kind == CU_EVT_CONNECT_DONE){
				if(e.err == 0 && e.new_sock != ESP_INVALID_SOCKET){
					g_link_state[e.sock] = CU_ESP_LS_DELAY;
					g_link_pending_sock[e.sock] = e.new_sock;
					g_link_ready_ms[e.sock] = e.ready_ms;
				}else{
					g_link_state[e.sock] = CU_ESP_LS_ERROR;
					g_link_err[e.sock] = e.err;
					g_link_notice_err[e.sock] = 1;
				}
			}else if(e.kind == CU_EVT_PING_DONE){
				g_ping_rtt = e.rtt_ms;
				g_ping_err = e.err;
				g_ping_ready_ms = e.ready_ms;
				g_ping_pending = 0;
				g_ping_ready = 1;
			}
		}
	}
#endif

	/* apply connect delay / TLS / open */
	{
		uint32 now = cu_esp_now_ms();

		for(uint32 s=0; s<ESP_MAX_LINKS; s++){
			if(g_link_state[s] == CU_ESP_LS_DELAY){
				if(now < g_link_ready_ms[s])
					continue;

				if(g_link_pending_sock[s] == ESP_INVALID_SOCKET){
					g_link_state[s] = CU_ESP_LS_ERROR;
					g_link_err[s] = -11;
					g_link_notice_err[s] = 1;
					continue;
				}

#if defined(ENABLE_OPENSSL) && !defined(__EMSCRIPTEN__)
				if(g_link_type[s] & ESP_PROTO_SSL){
					g_link_state[s] = CU_ESP_LS_TLS;
					continue;
				}
#endif
				/* plain TCP/UDP ready */
				esp_state.socks[s] = g_link_pending_sock[s];
				esp_state.proto[s] = g_link_type[s];

				g_link_pending_sock[s] = ESP_INVALID_SOCKET;
				g_link_state[s] = CU_ESP_LS_OPEN;
				g_link_notice_ok[s] = 1;
			}

#if defined(ENABLE_OPENSSL) && !defined(__EMSCRIPTEN__)
			if(g_link_state[s] == CU_ESP_LS_TLS){
				sint32 tr = cu_tls_step(s);
				if(tr == 0){
					esp_state.socks[s] = g_link_pending_sock[s];
					esp_state.proto[s] = g_link_type[s];

					g_link_pending_sock[s] = ESP_INVALID_SOCKET;
					g_link_state[s] = CU_ESP_LS_OPEN;
					g_link_notice_ok[s] = 1;
				}else if(tr < 0){
					g_link_state[s] = CU_ESP_LS_ERROR;
					g_link_err[s] = tr;
					g_link_notice_err[s] = 1;
				}
			}
#endif
		}
	}

	/* ping ready delay realism */
	if(g_ping_ready && g_ping_ready_ms){
		if(cu_esp_now_ms() < g_ping_ready_ms)
			return;
	}
}


sint32 cu_esp_net_connect(sint8 *hostname, uint32 sock, uint32 port, uint32 type){

	if(sock >= ESP_MAX_LINKS)
		return ESP_INVALID_SOCKET;

	/* clear any prior state */
	cu_esp_close_socket(sock);

	g_link_state[sock] = CU_ESP_LS_DNS;
	g_link_err[sock] = 0;
	g_link_notice_ok[sock] = 0;
	g_link_notice_err[sock] = 0;
	g_link_ready_ms[sock] = 0;
	g_link_pending_sock[sock] = ESP_INVALID_SOCKET;
	g_link_type[sock] = type;
	g_link_port[sock] = port;

	memset(g_link_host[sock], 0, sizeof(g_link_host[sock]));
	strncpy(g_link_host[sock], (const char *)hostname, sizeof(g_link_host[sock]) - 1);

#ifndef __EMSCRIPTEN__
	{
		cu_async_job_t j;
		memset(&j, 0, sizeof(j));
		j.kind = CU_JOB_CONNECT;
		j.sock = (uint8)sock;
		j.port = port;
		j.type = type;
		j.timeout_ms = 5000;
		strncpy(j.host, (const char *)hostname, sizeof(j.host) - 1);

		if(!cu_push_job(&j)){
			g_link_state[sock] = CU_ESP_LS_ERROR;
			g_link_err[sock] = -10;
			g_link_notice_err[sock] = 1;
			return ESP_INVALID_SOCKET;
		}
	}

	/* scheduled; completion will be observed in cu_esp_net_tick() */
	return 0;
#else
	/* Emscripten: keep old behavior for now (or build with pthreads and remove this) */
	return ESP_INVALID_SOCKET;
#endif
}

sint32 cu_esp_listen(uint32 port){
	/* disable */
	if(port == 0){
		cu_srv_close();
		return 0;
	}

	/* replace existing server */
	cu_srv_close();

	ESP_SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if(s == ESP_INVALID_SOCKET || s == ESP_SOCKET_ERROR)
		return -1;

	{
		int one = 1;
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
		setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, (int)sizeof(one));
#else
		setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, (socklen_t)sizeof(one));
#endif
	}

	{
		struct sockaddr_in sa;
		memset(&sa, 0, sizeof(sa));
		sa.sin_family = AF_INET;
		sa.sin_addr.s_addr = htonl(INADDR_ANY);
		sa.sin_port = htons((uint16)port);

		if(bind(s, (struct sockaddr *)&sa, (socklen_t)sizeof(sa)) != 0){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
			closesocket(s);
#else
			close(s);
#endif
			return -1;
		}
	}

	if(listen(s, 4) != 0){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
		closesocket(s);
#else
		close(s);
#endif
		return -1;
	}

	cu_sock_set_nonblocking(s);
	g_srv_sock = s;
	g_srv_port = port;
	g_srv_enabled = 1;

	return 0;
}


sint32 cu_esp_create_socket(uint32 s, uint32 proto, uint32 port){

	if(proto == ESP_PROTO_TCP)
		esp_state.socks[s] = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	else /* UDP */
		esp_state.socks[s] = socket(AF_INET, SOCK_DGRAM, 0);

	return esp_state.socks[s];
}


void cu_esp_close_socket(uint32 sock){

	if(sock == ESP_ALL_CONNECTIONS){
		for(uint32 i=0;i<ESP_MAX_LINKS;i++)
			cu_esp_close_socket(i);
		return;
	}

	if(sock >= ESP_MAX_LINKS)
		return;

#if defined(ENABLE_OPENSSL) && !defined(__EMSCRIPTEN__)
	if(g_tls_ssl[sock]){
		SSL_free(g_tls_ssl[sock]);
		g_tls_ssl[sock] = NULL;
	}
#endif

	if(esp_state.socks[sock] != ESP_INVALID_SOCKET && esp_state.socks[sock] != ESP_SOCKET_ERROR){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
		closesocket(esp_state.socks[sock]);
#else
		close(esp_state.socks[sock]);
#endif
	}

	esp_state.socks[sock] = ESP_INVALID_SOCKET;

	if(g_link_pending_sock[sock] != ESP_INVALID_SOCKET){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
		closesocket(g_link_pending_sock[sock]);
#else
		close(g_link_pending_sock[sock]);
#endif
		g_link_pending_sock[sock] = ESP_INVALID_SOCKET;
	}

	g_link_state[sock] = CU_ESP_LS_IDLE;
	g_link_err[sock] = 0;
	g_link_notice_ok[sock] = 0;
	g_link_notice_err[sock] = 0;
}


sint32 cu_esp_ping_async_start(const char *host, sint16 timeout_ms){

	if(!host || !*host)
		return -1;

	if(g_ping_pending)
		return -1;

	g_ping_pending = 1;
	g_ping_ready = 0;
	g_ping_rtt = -1;
	g_ping_err = 0;
	g_ping_ready_ms = 0;

#ifndef __EMSCRIPTEN__
	{
		cu_async_job_t j;
		memset(&j, 0, sizeof(j));
		j.kind = CU_JOB_PING;
		j.timeout_ms = timeout_ms;
		strncpy(j.host, host, sizeof(j.host) - 1);

		if(!cu_push_job(&j)){
			g_ping_pending = 0;
			return -1;
		}
		return 0;
	}
#else
	g_ping_pending = 0;
	return -1;
#endif
}

sint32 cu_esp_ping_async_poll(sint16 *rtt_ms){

	if(!g_ping_ready)
		return 0;

	if(g_ping_ready_ms && cu_esp_now_ms() < g_ping_ready_ms)
		return 0;

	g_ping_ready = 0;

	if(g_ping_err != 0)
		return -1;

	if(rtt_ms)
		*rtt_ms = g_ping_rtt;

	return 1;
}

sint32 cu_esp_get_last_error(){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	return WSAGetLastError();
#else
	return errno;
#endif
}


#if defined(ENABLE_OPENSSL) && !defined(__EMSCRIPTEN__)
static sint32 cu_ssl_to_sock_error(uint32 sock, int rc){
	int e = SSL_get_error(g_tls_ssl[sock], rc);

	if(e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE){
		/* emulate nonblocking socket would-block */
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
		WSASetLastError(WSAEWOULDBLOCK);
#else
		errno = EWOULDBLOCK;
#endif
		return ESP_SOCKET_ERROR;
	}

	if(e == SSL_ERROR_ZERO_RETURN){
		/* clean TLS close */
		return 0;
	}

	/* real TLS error */
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	WSASetLastError(WSAECONNRESET);
#else
	errno = ECONNRESET;
#endif
	return ESP_SOCKET_ERROR;
}
#endif




auint cu_esp_net_link_state(uint32 sock){
	if(sock >= ESP_MAX_LINKS)
		return CU_ESP_LS_ERROR;
	return (auint)g_link_state[sock];
}

auint cu_esp_net_link_take_connected(uint32 sock){
	if(sock >= ESP_MAX_LINKS)
		return 0;
	if(g_link_notice_ok[sock]){
		g_link_notice_ok[sock] = 0;
		return 1;
	}
	return 0;
}

auint cu_esp_net_link_take_error(uint32 sock, sint32 *err_out){
	if(sock >= ESP_MAX_LINKS)
		return 0;
	if(g_link_notice_err[sock]){
		g_link_notice_err[sock] = 0;
		if(err_out)
			*err_out = g_link_err[sock];
		return 1;
	}
	return 0;
}


sint16 ping_udp(const char *host, sint16 timeout_ms){
	struct addrinfo hints;
	struct addrinfo *res = NULL;
	int rc;
	uint32 start_ms, end_ms;

	if(host == NULL || *host == '\0')
		return -1;

	/* must have a valid UDP ping socket prepared by cu_esp_at_rst() */
	if(esp_state.ping_sock[1] == ESP_SOCKET_ERROR)
		return -1;

	if(timeout_ms <= 0)
		timeout_ms = 5000;

	memset(&hints, 0, sizeof(hints));
	hints.ai_family   = AF_INET;
	hints.ai_socktype = SOCK_DGRAM;
	hints.ai_protocol = IPPROTO_UDP;

	/* use a high, mostly-unused port for "UDP ping" */
	rc = getaddrinfo(host, "33434", &hints, &res);
	if(rc != 0 || res == NULL)
		return -1;

	start_ms = cu_esp_now_ms();

	const char payload[] = "CUzeBox UDP ping";
	int sent = sendto(esp_state.ping_sock[1],(const char *)payload,(int)sizeof(payload),0,res->ai_addr,(int)res->ai_addrlen);

	freeaddrinfo(res);

	if(sent < 0){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
		int err = WSAGetLastError();
		if(err == ESP_WOULD_BLOCK || err == ESP_EAGAIN)
			return -1;
#else
		if(errno == ESP_WOULD_BLOCK || errno == ESP_EAGAIN)
			return -1;
#endif
		/* any real send error -> treat as ping failure */
		return -1;
	}

	end_ms = cu_esp_now_ms();

	/* clamp to sint16 range just in case */
	if(end_ms <= start_ms)
		return 0;

	{
		uint32 delta = end_ms - start_ms;
		if(delta > 0x7FFFu)
			delta = 0x7FFFu;
		return (sint16)delta;
	}
}


/* ------------------------------------------------------------------------- */
/* Ping: TCP connect RTT                                                      */
/* ------------------------------------------------------------------------- */

static sint16 ping_tcp_port(const char *host, const char *portstr, sint16 timeout_ms){
	struct addrinfo hints;
	struct addrinfo *res = NULL;
	struct addrinfo *p;
	uint32 start_ms, end_ms;

	if(!host || !*host)
		return -1;

	if(timeout_ms <= 0)
		timeout_ms = 5000;

	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	hints.ai_protocol = IPPROTO_TCP;

	if(getaddrinfo(host, portstr, &hints, &res) != 0 || !res)
		return -1;

	start_ms = cu_esp_now_ms();

	for(p = res; p; p = p->ai_next){
		ESP_SOCKET s = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
		if(s == ESP_INVALID_SOCKET || s == ESP_SOCKET_ERROR)
			continue;

		if(cu_sock_connect_timeout(s, (const struct sockaddr *)p->ai_addr, (socklen_t)p->ai_addrlen, timeout_ms) == 0){
			end_ms = cu_esp_now_ms();
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
			closesocket(s);
#else
			close(s);
#endif
			freeaddrinfo(res);

			if(end_ms <= start_ms)
				return 0;

			{
				uint32 delta = end_ms - start_ms;
				if(delta > 0x7FFFu)
					delta = 0x7FFFu;
				return (sint16)delta;
			}
		}

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
		closesocket(s);
#else
		close(s);
#endif
	}

	freeaddrinfo(res);
	return -1;
}

static sint16 ping_tcp(const char *host, sint16 timeout_ms){
	sint16 r;

	/* prefer TLS port first */
	r = ping_tcp_port(host, "443", timeout_ms);
	if(r >= 0)
		return r;

	return ping_tcp_port(host, "80", timeout_ms);
}

/* ------------------------------------------------------------------------- */
/* Ping: ICMP                                                                 */
/* ------------------------------------------------------------------------- */

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)

static sint16 ping_icmp(const char *host, sint16 timeout_ms){
	struct addrinfo hints;
	struct addrinfo *res = NULL;
	IPAddr ip;
	DWORD rc;
	uint8 reply_buf[sizeof(ICMP_ECHO_REPLY) + 64];
	const char payload[] = "CUzeBox ICMP ping";

	if(!host || !*host)
		return -1;
	if(!g_ping_icmp_h || g_ping_icmp_h == INVALID_HANDLE_VALUE)
		return -1;

	if(timeout_ms <= 0)
		timeout_ms = 5000;

	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET; /* IcmpSendEcho is IPv4 */
	hints.ai_socktype = SOCK_STREAM;

	if(getaddrinfo(host, NULL, &hints, &res) != 0 || !res)
		return -1;

	ip = ((struct sockaddr_in *)res->ai_addr)->sin_addr.s_addr;
	freeaddrinfo(res);

	memset(reply_buf, 0, sizeof(reply_buf));

	rc = IcmpSendEcho(
		g_ping_icmp_h,
		ip,
		(void *)payload,
		(uint16)sizeof(payload),
		NULL,
		reply_buf,
		(DWORD)sizeof(reply_buf),
		(DWORD)timeout_ms
	);

	if(rc == 0)
		return -1;

	{
		ICMP_ECHO_REPLY *rep = (ICMP_ECHO_REPLY *)reply_buf;
		uint32 rtt = (uint32)rep->RoundTripTime;
		if(rtt > 0x7FFFu)
			rtt = 0x7FFFu;
		return (sint16)rtt;
	}
}

#else /* POSIX raw ICMP */

static sint16 ping_icmp(const char *host, sint16 timeout_ms){
	struct addrinfo hints;
	struct addrinfo *res = NULL;
	struct sockaddr_in dst;
	uint8 pkt[sizeof(struct icmphdr) + 32];
	uint8 rx[1500];
	uint32 start_ms, end_ms;
	fd_set rfds;
	struct timeval tv;
	int rc;
	uint16 id;
	struct icmphdr *ih;

	if(!host || !*host)
		return -1;
	if(g_ping_icmp_sock == ESP_INVALID_SOCKET || g_ping_icmp_sock == ESP_SOCKET_ERROR)
		return -1;

	if(timeout_ms <= 0)
		timeout_ms = 5000;

	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_RAW;

	if(getaddrinfo(host, NULL, &hints, &res) != 0 || !res)
		return -1;

	memset(&dst, 0, sizeof(dst));
	dst.sin_family = AF_INET;
	dst.sin_addr = ((struct sockaddr_in *)res->ai_addr)->sin_addr;
	freeaddrinfo(res);

	memset(pkt, 0, sizeof(pkt));
	ih = (struct icmphdr *)pkt;
	ih->type = ICMP_ECHO;
	ih->code = 0;
	id = (uint16)getpid();
	ih->un.echo.id = htons(id);
	ih->un.echo.sequence = htons(g_ping_seq++);
	/* payload can be anything; keep deterministic-ish */
	for(uint32 i=0; i<32; i++)
		pkt[sizeof(struct icmphdr) + i] = (uint8)(i * 7u + 3u);
	ih->checksum = 0;
	ih->checksum = cu_esp_checksum_oc(pkt, (sint32)sizeof(pkt));

	start_ms = cu_esp_now_ms();

	rc = (int)sendto(g_ping_icmp_sock, pkt, (int)sizeof(pkt), 0, (struct sockaddr *)&dst, (socklen_t)sizeof(dst));
	if(rc < 0)
		return -1;

	FD_ZERO(&rfds);
	FD_SET(g_ping_icmp_sock, &rfds);
	tv.tv_sec = (long)(timeout_ms / 1000);
	tv.tv_usec = (long)((timeout_ms % 1000) * 1000);

	rc = select((int)(g_ping_icmp_sock + 1), &rfds, NULL, NULL, &tv);
	if(rc <= 0)
		return -1;

	{
		struct sockaddr_in src;
		socklen_t sl = sizeof(src);
		int n = (int)recvfrom(g_ping_icmp_sock, rx, (int)sizeof(rx), 0, (struct sockaddr *)&src, &sl);
		if(n <= 0)
			return -1;

		/* raw ICMP socket includes IP header on Linux */
		if(n < (int)(sizeof(struct iphdr) + sizeof(struct icmphdr)))
			return -1;

		{
			struct iphdr *ip = (struct iphdr *)rx;
			uint32 ihl = (uint32)(ip->ihl * 4u);
			if(n < (int)(ihl + sizeof(struct icmphdr)))
				return -1;

			ih = (struct icmphdr *)(rx + ihl);
			if(ih->type != ICMP_ECHOREPLY)
				return -1;
			if(ntohs(ih->un.echo.id) != id)
				return -1;
		}
	}

	end_ms = cu_esp_now_ms();
	if(end_ms <= start_ms)
		return 0;

	{
		uint32 delta = end_ms - start_ms;
		if(delta > 0x7FFFu)
			delta = 0x7FFFu;
		return (sint16)delta;
	}
}

#endif

sint32 cu_esp_host_serial_start(){

	if(esp_state.host_serial_port != 0)
		cu_esp_host_serial_end();

	auint original_baud = esp_state.baud_rate;
	auint baud = original_baud;

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	esp_state.host_serial_port = CreateFileA((LPCSTR)esp_state.host_serial_device_name, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
	if(esp_state.host_serial_port == INVALID_HANDLE_VALUE){
		print_message("ESP ERROR: Host Serial CreateFileA() failed: %u\n", (unsigned int)GetLastError());
		return ESP_SERIAL_OPEN_ERROR;
	}

	// Flush away any bytes previously read or written.
	BOOL success = FlushFileBuffers(esp_state.host_serial_port);
	if(!success){
		print_message("ESP ERROR: Host Serial FlushFileBuffers() failed: %lu\n", (DWORD)GetLastError());
		CloseHandle(esp_state.host_serial_port);
		return ESP_SERIAL_OPEN_ERROR;
	}

	COMMTIMEOUTS timeouts = {0};
	timeouts.ReadIntervalTimeout = MAXDWORD; /* this is important for non-blocking without overlapped io */
	timeouts.ReadTotalTimeoutConstant = 0;
	timeouts.ReadTotalTimeoutMultiplier = 0;
	timeouts.WriteTotalTimeoutConstant = 0;
	timeouts.WriteTotalTimeoutMultiplier = 0;

	success = SetCommTimeouts(esp_state.host_serial_port, &timeouts);
	if(!success){
		print_error("ESP ERROR: Host Serial SetCommTimeouts(): %lu\n", (DWORD)GetLastError());
		CloseHandle(esp_state.host_serial_port);
		return ESP_SERIAL_OPEN_ERROR;
	}

	// Set the baud rate and other options.
	DCB state = {0};
	state.DCBlength = sizeof(DCB);
	state.BaudRate = baud;
	state.ByteSize = 8;
	state.Parity = NOPARITY;
	state.StopBits = ONESTOPBIT;
	success = SetCommState(esp_state.host_serial_port, &state);
	if(!success){
		print_message("ESP ERROR: Host Serial SetCommState() for [%s] failed: %lu\n", esp_state.host_serial_device_name, (DWORD)GetLastError());
		CloseHandle(esp_state.host_serial_port);
		return ESP_SERIAL_OPEN_ERROR;
	}
#else
	switch(baud){ //have to convert to a defined constant
		case 2400: baud = B2400; break;
		case 4800: baud = B4800; break;
		case 9600: baud = B9600; break;
		case 19200: baud = B19200; break;
		case 38400: baud = B38400; break;// all after this are not POSIX?! 
		case 57600: baud = B57600; break;
		case 115200: baud = B115200; break;
		case 230400: baud = B230400; break;
		case 460800: baud = B460800; break;
		case 500000: baud = B500000; break;
		case 576000: baud = B576000; break;
		case 921600: baud = B921600; break;
		case 1000000: baud = B1000000; break;
		case 1152000: baud = B1152000; break;
		case 1500000: baud = B1500000; break;
		case 2000000: baud = B2000000; break;
		case 2500000: baud = B2500000; break;
		default:
			print_message("ESP ERROR: Host Serial baud conversion failed, [%d] is not supported\n", original_baud);
			return ESP_SERIAL_OPEN_ERROR;
			break;
	}

	struct termios port_settings;
	memset(&port_settings, 0, sizeof(port_settings));
	port_settings.c_cflag = CS8 | 0 | 0 | CLOCAL | CREAD;//8|N|1|...
	port_settings.c_iflag = IGNPAR;
	port_settings.c_oflag = 0;
	port_settings.c_lflag = 0;
	port_settings.c_cc[VMIN] = 0;// block untill n bytes are received
	port_settings.c_cc[VTIME] = 0;// block untill a timer expires (n * 100 mSec.)	
	cfsetispeed(&port_settings, B115200);

	esp_state.host_serial_port = open((char *)esp_state.host_serial_device_name, O_RDWR | O_NOCTTY | O_NDELAY);

	if(esp_state.host_serial_port == -1){
		print_message("ESP ERROR: Host Serial open() for [%s] failed: %d\n", esp_state.host_serial_device_name, (int)cu_esp_get_last_error());
		return ESP_SERIAL_OPEN_ERROR;
	}
	baud = original_baud;
#endif

	print_message("ESP Host Serial initialized: [%s] @ %d\n", esp_state.host_serial_device_name, original_baud);

	return 0;
}


void cu_esp_host_serial_end(){
	
}

void cu_esp_host_serial_write(uint8 c){
//printf("WROTE HOST BYTE [%c]\n", c);
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	DWORD written;
	BOOL success = WriteFile(esp_state.host_serial_port, &c, 1, &written, NULL);

	if(!success || written != 1)
		print_message("ESP ERROR: failed to write host serial byte\n");
#else
	ssize_t r = write(esp_state.host_serial_port, &c, 1);
	if(r != 1){
		print_message("ESP ERROR: failed to write host serial byte\n");
	}
#endif
}

uint8 cu_esp_host_serial_read(){
//printf("HOST SERIAL READ\n");
	uint8 c[2];
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	DWORD received;
	BOOL success = ReadFile(esp_state.host_serial_port, c, 1, &received, NULL);
	if(!success){
		print_message("ESP ERROR: failed to read from host serial port: %d\n", cu_esp_get_last_error());
		return 0;
	}
#else
	ssize_t received = read(esp_state.host_serial_port, c, 1);
	if(received == -1){
//		print_message("ESP ERROR: failed to read from host serial port: %d\n", cu_esp_get_last_error());
		return 0;
	}
#endif
	//return received;
//printf("WROTE HOST BYTE [%c]\n", c[0]);
	return c[0];
}

auint cu_esp_host_serial_rx_bytes_ready(){ /* this is inefficient, should just try to read a byte, buffer and flag if it's pre-read, then serve it next... */
//printf("CHECKED HOST SERIAL RX READY\n");
return 1;
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
/*	long nbytes;
	ioctl(esp_state.host_serial_port, FIONREAD, &nbytes);
	return (nbytes > 0);
*/
	COMSTAT comstat;
	DWORD dwError = 0;
	ClearCommError(esp_state.host_serial_port, &dwError, &comstat);
	return (comstat.cbInQue > 0);
#else
	int nbytes;
	ioctl(esp_state.host_serial_port, FIONREAD, &nbytes);
if(nbytes < 1)
printf("no host serial byte\n");
else
printf("GOT HOST SERIAL BYTE********\n");
	return (nbytes > 0);
#endif
}


void cu_esp_reset_factory(){

	esp_state.uart_baud_bits_module_default = ESP_FACTORY_DEFAULT_BAUD_BITS; /* 9600 baud */
	esp_state.uart_baud_bits_module = ESP_FACTORY_DEFAULT_BAUD_BITS;
	esp_state.baud_rate=9600UL;
	esp_state.uart_logging = 0;
	esp_state.emulation_model = 3;
	esp_state.sleep_mode = 2;

	memset(esp_state.soft_ap_name,'\0',sizeof(esp_state.soft_ap_name));
	sprintf((char *)esp_state.soft_ap_name,"CUzeBox SoftAP");
		
	memset(esp_state.soft_ap_pass,'\0',sizeof(esp_state.soft_ap_pass));
	sprintf((char *)esp_state.soft_ap_pass,"s0m3p4ssw0rd");
		
	memset(esp_state.soft_ap_mac,'\0',sizeof(esp_state.soft_ap_mac));
	sprintf((char *)esp_state.soft_ap_mac,"ec:44:4a:67:cb:d8");
		
	memset(esp_state.soft_ap_ip,'\0',sizeof(esp_state.soft_ap_ip));
	sprintf((char *)esp_state.soft_ap_ip,"10.0.0.1");

	memset(esp_state.wifi_name,'\0',sizeof(esp_state.wifi_name));
	sprintf((char *)esp_state.wifi_name,"uzenet");

	memset(esp_state.wifi_pass,'\0',sizeof(esp_state.wifi_pass));
	sprintf((char *)esp_state.wifi_pass,"s0m3p4ssw0rd");

	memset(esp_state.wifi_mac,'\0',sizeof(esp_state.wifi_mac));
	sprintf((char *)esp_state.wifi_mac,"60:22:32:e5:f3:85");

	memset(esp_state.wifi_ip,'\0',sizeof(esp_state.wifi_ip));
	sprintf((char *)esp_state.wifi_ip,"10.0.0.2");

	memset(esp_state.ethernet_mac,'\0',sizeof(esp_state.ethernet_mac));
	sprintf((char *)esp_state.ethernet_mac,"60:22:32:e5:f3:85");

	memset(esp_state.ethernet_ip,'\0',sizeof(esp_state.ethernet_ip));
	sprintf((char *)esp_state.ethernet_ip,"10.0.0.2");

	memset(esp_state.bluetooth_mac,'\0',sizeof(esp_state.bluetooth_mac));
	sprintf((char *)esp_state.bluetooth_mac,"60:22:32:e5:f3:85");

	memset(esp_state.bluetooth_ip,'\0',sizeof(esp_state.bluetooth_ip));
	sprintf((char *)esp_state.bluetooth_ip,"10.0.0.2");

	memset(esp_state.uart_logging_fname,'\0',sizeof(esp_state.uart_logging_fname));
	sprintf((char *)esp_state.uart_logging_fname,"uart-debug.dat");

	memset(esp_state.uart_playback_fname,'\0',sizeof(esp_state.uart_playback_fname));
	sprintf((char *)esp_state.uart_playback_fname,"uart-debug.dat");
	
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	strcpy((char *)esp_state.host_serial_device_name, "COM3");
#else
	strcpy((char *)esp_state.host_serial_device_name, "/dev/ttyUSB0");
#endif

}



void cu_esp_save_config(){

	esp_state.flash_dirty = 0;

	FILE *f = fopen("esp.cfg","w");
	if(f == NULL){ /* we always load at least once before a save, so this should have been created... */
		print_message("ESP ERROR: Can't open esp.cfg to save settings\n");
		return;
	}

	fprintf(f, "Select device model(0 = disabled, 1 = ESP8266, 2 = ESP32, 3 = ESP32-ETH01)\n");
	fprintf(f, "EmulationModel=\"%d\"\n", esp_state.emulation_model);

	fprintf(f, "\nSoftApName=\"%s\"\n", esp_state.soft_ap_name);
	fprintf(f, "SoftApPass=\"%s\"\n", esp_state.soft_ap_pass);
	fprintf(f, "SoftApMac=\"%s\"\n", esp_state.soft_ap_mac);
	fprintf(f, "SoftApIp=\"%s\"\n", esp_state.soft_ap_ip);

	fprintf(f, "WifiName=\"%s\"\n", esp_state.wifi_name);
	fprintf(f, "WifiPass=\"%s\"\n", esp_state.wifi_pass);
	fprintf(f, "WifiMac=\"%s\"\n", esp_state.wifi_mac);
	fprintf(f, "WifiIp=\"%s\"\n", esp_state.wifi_ip); /* 0.0.0.0 = DHCP */
	fprintf(f, "WifiChannel=\"%d\"\n", esp_state.wifi_channel);
	fprintf(f, "WifiMode=\"%d\"\n", esp_state.wifi_mode);
	fprintf(f, "WifiEnc=\"%d\"\n", esp_state.wifi_enc);
	fprintf(f, "WifiRssi=\"%d\"\n", esp_state.wifi_rssi);
	fprintf(f, "WifiPciEn=\"%d\"\n", esp_state.wifi_pci_en);
	fprintf(f, "WifiReconnInterval=\"%d\"\n", esp_state.wifi_reconn_interval);
	fprintf(f, "WifiListenInterval=\"%d\"\n", esp_state.wifi_listen_interval);
	fprintf(f, "WifiScanMode=\"%d\"\n", esp_state.wifi_scan_mode);
	fprintf(f, "WifiJapTimeout=\"%d\"\n", esp_state.wifi_jap_timeout);
	fprintf(f, "WifiPmf=\"%d\"\n", esp_state.wifi_pmf);

	fprintf(f, "EthernetMac=\"%s\"\n", esp_state.ethernet_mac);
	fprintf(f, "EthernetIp=\"%s\"\n", esp_state.ethernet_ip); /* 0.0.0.0 = DHCP */
	fprintf(f, "BluetoothMac=\"%s\"\n", esp_state.bluetooth_mac);
	fprintf(f, "BluetoothIp=\"%s\"\n", esp_state.bluetooth_ip); /* 0.0.0.0 = DHCP */
	fprintf(f, "UzenetPass=\"%s\"\n", esp_state.uzenet_pass);
	fprintf(f, "Baud=\"%d\"\n", esp_state.baud_rate);
	fprintf(f, "SntpEnabled=\"%d\"\n", esp_state.sntp_enabled);
	fprintf(f, "SntpTimeZone=\"%d\"\n", esp_state.sntp_timezone);
	fprintf(f, "SntpServer0=\"%s\"\n", esp_state.sntp_server[0]);
	fprintf(f, "SntpServer1=\"%s\"\n", esp_state.sntp_server[1]);
	fprintf(f, "SntpServer2=\"%s\"\n", esp_state.sntp_server[2]);
	fprintf(f, "SleepMode=\"%d\"\n", esp_state.sleep_mode);

	fprintf(f, "\n#Uart Logging Debug(0 = off, 1 = binary file, 2 = Host Serial)\n");
	fprintf(f, "UartLogging=\"%d\"\n", esp_state.uart_logging);
	fprintf(f, "UartLoggingFile=\"%s\"\n", esp_state.uart_logging_fname);

	fprintf(f, "\n#Uart Playback(0 = off, 1 = on)\n");
	fprintf(f, "UartPlayback=\"%d\"\n", esp_state.uart_playback);
	fprintf(f, "UartPlaybackFile=\"%s\"\n", esp_state.uart_playback_fname);

	fprintf(f, "\n#Allows you to Tx/Rx UART data between Uzebox and a device connected to a serial cable(ESP emulation disabled)\n");
	fprintf(f, "HostSerialBypass=\"%d\"\n", esp_state.host_serial_bypass);
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	fprintf(f, "\n#Windows(sometimes COM9 or any other number, find your COM devices with:\n");
	fprintf(f, "#reg query HKLM\\HARDWARE\\DEVICEMAP\\SERIALCOMM')\n");
	fprintf(f, "#alternatively check Control Panel->Device Manager->Ports(COM & LPT)\n");
#else
	fprintf(f, "\n#Linux(usually /dev/ttyUSB0, find your serial devices with 'dmesg | grep tty')\n");
	fprintf(f, "#to open a serial device without running the emulator in sudo, add your user to the dialout group:\n");
	fprintf(f, "#sudo adduser $USER dialout\n");
#endif
	fprintf(f, "HostSerialDevice=\"%s\"\n", esp_state.host_serial_device_name);
	fclose(f);
	print_message("ESP: Saved Config esp.cfg\n");
}


auint cu_esp_load_config(){
	esp_state.flash_dirty = 0;
	auint ret = 0;

	FILE *f = fopen("esp.cfg","r");
	if(f == NULL){ /* try creating a fresh config */
		print_message("\nESP: esp.cfg settings file does not exist, using factory defaults\n");
		cu_esp_reset_factory();
		cu_esp_save_config();
		return 0;
	}

	char buf[512];
	char tmp[128];
	while(fgets(buf, sizeof(buf), f)){ /* parse each line */
		if(buf[strspn(buf, " ")] == '\n') /* accept blank lines */
			continue;
		if(buf[0] == '#') /* accept comment lines */
			continue;

		if(sscanf(buf, " EmulationModel = \"%u\" ", &esp_state.emulation_model)){
			continue;
		}else if(sscanf(buf, " SoftApName = \"%[^\"]\" ", esp_state.soft_ap_name)){
			continue;
		}else if(sscanf(buf, " SoftApPass = \"%[^\"]\" ", esp_state.soft_ap_pass)){
			continue;
		}else if(sscanf(buf, " SoftApMac = \"%[^\"]\" ", esp_state.soft_ap_mac)){
			continue;
		}else if(sscanf(buf, " SoftApIp = \"%[^\"]\" ", esp_state.soft_ap_ip)){
			continue;
		}else if(sscanf(buf, " WifiName = \"%[^\"]\" ", esp_state.wifi_name)){
			continue;
		}else if(sscanf(buf, " WifiPass = \"%[^\"]\" ", esp_state.wifi_pass)){
			continue;
		}else if(sscanf(buf, " WifiMac = \"%[^\"]\" ", esp_state.wifi_mac)){
			continue;
		}else if(sscanf(buf, " WifiIp = \"%[^\"]\" ", esp_state.wifi_ip)){
			continue;
		}else if(sscanf(buf, " WifiChannel = \"%d\" ", &esp_state.wifi_channel)){
			continue;
		}else if(sscanf(buf, " WifiMode = \"%d\" ", &esp_state.wifi_mode)){
			continue;
		}else if(sscanf(buf, " WifiEnc = \"%d\" ", &esp_state.wifi_enc)){
			continue;
		}else if(sscanf(buf, " WifiRssi = \"%d\" ", &esp_state.wifi_rssi)){
			continue;
		}else if(sscanf(buf, " WifiPciEn = \"%d\" ", &esp_state.wifi_pci_en)){
			continue;
		}else if(sscanf(buf, " WifiReconnInterval = \"%d\" ", &esp_state.wifi_reconn_interval)){
			continue;
		}else if(sscanf(buf, " WifiListenInterval = \"%d\" ", &esp_state.wifi_listen_interval)){
			continue;
		}else if(sscanf(buf, " WifiScanMode = \"%d\" ", &esp_state.wifi_scan_mode)){
			continue;
		}else if(sscanf(buf, " WifiJapTimeout = \"%d\" ", &esp_state.wifi_jap_timeout)){
			continue;
		}else if(sscanf(buf, " WifiPmf = \"%d\" ", &esp_state.wifi_pmf)){
			continue;
		}else if(sscanf(buf, " EthernetMac = \"%[^\"]\" ", esp_state.ethernet_mac)){
			continue;
		}else if(sscanf(buf, " EthernetIp = \"%[^\"]\" ", esp_state.ethernet_ip)){
			continue;
		}else if(sscanf(buf, " BluetoothMac = \"%[^\"]\" ", esp_state.bluetooth_mac)){
			continue;
		}else if(sscanf(buf, " BluetoothIp = \"%[^\"]\" ", esp_state.bluetooth_ip)){
			continue;
		}else if(sscanf(buf, " UzenetPass = \"%[^\"]\" ", esp_state.uzenet_pass)){
			continue;
		}else if(sscanf(buf, " UartLogging = \"%u\" ", &esp_state.uart_logging)){
			continue;
		}else if(sscanf(buf, " UartLoggingFile = \"%[^\"]\" ", esp_state.uart_logging_fname)){
			continue;
		}else if(sscanf(buf, " UartPlayback = \"%u\" ", &esp_state.uart_logging)){
			continue;
		}else if(sscanf(buf, " UartPlaybackFile = \"%[^\"]\" ", esp_state.uart_playback_fname)){
			continue;
		}else if(sscanf(buf, " Baud = \"%u\" ", &esp_state.baud_rate)){
			continue;
		}else if(sscanf(buf, " SleepMode = \"%d\" ", &esp_state.sleep_mode)){
			continue;
		}else if(sscanf(buf, " SntpEnabled = \"%u\" ", &esp_state.sntp_enabled)){
			continue;
		}else if(sscanf(buf, " SntpTimezone = \"%d\" ", &esp_state.sntp_timezone)){
			continue;
		}else if(sscanf(buf, " SntpServer0 = \"%[^\"]\" ", esp_state.sntp_server[0])){
			continue;
		}else if(sscanf(buf, " SntpServer1 = \"%[^\"]\" ", esp_state.sntp_server[1])){
			continue;
		}else if(sscanf(buf, " SntpServer2 = \"%[^\"]\" ", esp_state.sntp_server[2])){
			continue;
		}else if(sscanf(buf, " HostSerialBypass = \"%u\" ", &esp_state.host_serial_bypass)){
			continue;
		}else if(sscanf(buf, " HostSerialDevice = \"%[^\"]\" ", tmp)){ /* get the name of a hardware serial device on the host machine(OS dependent) */
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
			if(strstr(tmp, "COM") != NULL) /* ignore non-Windows entries */
				strcpy((char *)esp_state.host_serial_device_name, tmp);
#else
			if(strstr(tmp, "/dev/") != NULL) /* ignore non-Linux entries */
				strcpy((char *)esp_state.host_serial_device_name, tmp);
#endif
			continue;

		}
	}

	esp_state.uart_baud_bits_module_default = ESP_FACTORY_DEFAULT_BAUD_BITS; /* 9600 baud */
	esp_state.uart_baud_bits_module = ESP_FACTORY_DEFAULT_BAUD_BITS;
	esp_state.baud_rate=9600UL;
	esp_state.uart_logging = 3;
//	esp_state.emulation_model = 3;

	esp_state.sntp_enabled = 1;
	if(strlen((char *)esp_state.sntp_server[0]) < 1)
		sprintf((char *)esp_state.sntp_server[0],"%s",default_sntp_server0);
		
	if(strlen((char *)esp_state.sntp_server[1]) < 1)
		sprintf((char *)esp_state.sntp_server[1],"%s",default_sntp_server1);
		
	if(strlen((char *)esp_state.sntp_server[2]) < 1)
		sprintf((char *)esp_state.sntp_server[2],"%s",default_sntp_server2);


	if(strlen((char *)esp_state.soft_ap_name) < 1)
		sprintf((char *)esp_state.soft_ap_name,"CUzeBox SoftAP");
		
	if(strlen((char *)esp_state.soft_ap_pass) < 1)
		sprintf((char *)esp_state.soft_ap_pass,"s0m3p4ssw0rd");

	if(strlen((char *)esp_state.soft_ap_mac) < 1)	
		sprintf((char *)esp_state.soft_ap_mac,"ec:44:4a:67:cb:d8");

	if(strlen((char *)esp_state.soft_ap_ip) < 1)		
		sprintf((char *)esp_state.soft_ap_ip,"10.0.0.1");

	if(strlen((char *)esp_state.wifi_name) < 1)
		sprintf((char *)esp_state.wifi_name,"uzenet");

	if(strlen((char *)esp_state.wifi_pass) < 1)
		sprintf((char *)esp_state.wifi_pass,"s0m3p4ssw0rd");

	if(strlen((char *)esp_state.wifi_mac) < 1)
		sprintf((char *)esp_state.wifi_mac,"60:22:32:e5:f3:85");

	if(strlen((char *)esp_state.wifi_ip) < 1)
		sprintf((char *)esp_state.wifi_ip,"10.0.0.2");

	if(strlen((char *)esp_state.ethernet_mac) < 1)
		sprintf((char *)esp_state.ethernet_mac,"60:22:32:e5:f3:85");

	if(strlen((char *)esp_state.ethernet_ip) < 1)
		sprintf((char *)esp_state.ethernet_ip,"10.0.0.2");

	if(strlen((char *)esp_state.bluetooth_mac) < 1)
		sprintf((char *)esp_state.bluetooth_mac,"60:22:32:e5:f3:85");

	if(strlen((char *)esp_state.bluetooth_ip) < 1)
		sprintf((char *)esp_state.bluetooth_ip,"10.0.0.2");

	if(strlen((char *)esp_state.uart_logging_fname) < 1)
		sprintf((char *)esp_state.uart_logging_fname,"uart-debug.dat");

	if(strlen((char *)esp_state.uart_playback_fname) < 1)
		sprintf((char *)esp_state.uart_playback_fname,"uart-debug.dat");


	if(esp_state.uart_logging && esp_state.uart_logging < 2 && esp_state.uart_playback){ /* can still playback a file with output to Host Serial for debugging */
		esp_state.uart_logging = 0;
		print_message("***UART Logging disabled due to UART file playback[%s]\n", esp_state.uart_logging_fname);
	}

	print_message("ESP: Loaded CFG File:\n");
	
	char emu_mod[32];
	if(esp_state.emulation_model == 0)
		sprintf(emu_mod, "disabled");
	else if(esp_state.emulation_model == 1)
		sprintf(emu_mod, "ESP8266");
	else if(esp_state.emulation_model == 2)
		sprintf(emu_mod, "ESP32");
	else
		sprintf(emu_mod, "ESP32-ETH01");
	print_message("\tEmulationModel[%d=%s]\n", esp_state.emulation_model, emu_mod);
	print_message("\tWifiName[%s]\n", esp_state.wifi_name);
	print_message("\tWifiPass[%s]\n", esp_state.wifi_pass);
	print_message("\tWifiMac[%s]\n", esp_state.wifi_mac);
	print_message("\tWifiIp[%s]\n", esp_state.wifi_ip);
	print_message("\tSoftApName[%s]\n", esp_state.soft_ap_name);
	print_message("\tSoftApPass[%s]\n", esp_state.soft_ap_pass);
	print_message("\tSoftApMac[%s]\n", esp_state.soft_ap_mac);
	print_message("\tSoftApIp[%s]\n", esp_state.soft_ap_ip);
	print_message("\tEthernetMac[%s]\n", esp_state.ethernet_mac);
	print_message("\tEthernetIp[%s]\n", esp_state.ethernet_ip);
	print_message("\tBluetoothMac[%s]\n", esp_state.bluetooth_mac);
	print_message("\tBluetoothIp[%s]\n", esp_state.bluetooth_ip);
	print_message("\tBaud[%d]\n", esp_state.baud_rate);
	print_message("\tSntpEnabled[%d]\n", esp_state.sntp_enabled);
	print_message("\tSntpTimezone[%d]\n", esp_state.sntp_timezone);
	print_message("\tSntpServer0[%s]\n", esp_state.sntp_server[0]);
	print_message("\tSntpServer1[%s]\n", esp_state.sntp_server[1]);
	print_message("\tSntpServer2[%s]\n", esp_state.sntp_server[2]);
	print_message("\tUartLogging[%d]\n", esp_state.uart_logging);
	print_message("\tUartLoggingFile[%s]\n", esp_state.uart_logging_fname);
	print_message("\tUartPlayback[%d]\n", esp_state.uart_playback);
	print_message("\tUartPlaybackFile[%s]\n", esp_state.uart_playback_fname);
	print_message("\tHostSerialBypass[%d]\n", esp_state.host_serial_bypass);
	print_message("\tHostSerialDevice[%s]\n", esp_state.host_serial_device_name);
	fclose(f);

//cu_esp_host_serial_start();
//cu_esp_host_serial_write('c');
	if(esp_state.host_serial_bypass){
		if(cu_esp_host_serial_start())
			esp_state.host_serial_bypass = 0; /* stop logging to serial if the open failed */
		else
			print_message("ESP Opened Host Serial Device [%s] for bypass\n", esp_state.host_serial_device_name);
	}

	//only open a log or playback file once per system reset(user code will commonly reset the module 1 or more times, the timing is based on the CPU)
	if(!esp_state.uart_logging_started && esp_state.uart_logging && esp_state.uart_logging < 3){ /* logging output */

		esp_state.uart_logging_started = 1;
		if(esp_state.uart_logging == 1) /* text mode(large) */
			esp_state.uart_logging_file = fopen((char *)esp_state.uart_logging_fname, "w");
		else if(esp_state.uart_logging == 2){ /* binary mode */
			esp_state.uart_logging_file = fopen((char *)esp_state.uart_logging_fname, "wb");
		}else if(!esp_state.host_serial_bypass){ /* host serial output */
			if(cu_esp_host_serial_start())
				esp_state.uart_logging = 0; /* stop logging to serial if the open failed */
			else
				print_message("ESP Opened Host Serial Device [%s] for logging\n", esp_state.host_serial_device_name);
		}

		if(esp_state.uart_logging < 3 && esp_state.uart_logging_file == NULL){ /* failed to open file for write? */
			print_message("ESP ERROR: failed to open [%s] for UART logging\n", esp_state.uart_logging_fname);
			esp_state.uart_logging = 0;
		}else if(esp_state.uart_logging < 3 && esp_state.uart_logging_file != NULL){ /* succeeded on opening for write? */
			print_message("ESP UART logging started [%d][%s]\n", esp_state.uart_logging, esp_state.uart_logging_fname);
		}
	}else if(!esp_state.uart_playback_started && esp_state.uart_playback){ /* playback input(binary file only) */

		esp_state.uart_playback_started = 1;
		esp_state.uart_playback_file = fopen((char *)esp_state.uart_playback_fname, "rb");
		if(esp_state.uart_playback_file == NULL){ /* failed to open file for read? */
			print_message("ESP ERROR: failed to open [%s] for UART playback\n", esp_state.uart_playback_fname);
			esp_state.uart_playback = 0;
		}else
			print_message("ESP UART playback started [%s]\n", esp_state.uart_playback_fname);
			
	}

	if(!esp_state.uart_logging_started && esp_state.uart_logging == 3)
		cu_esp_host_serial_start();
	
	return ret;
}

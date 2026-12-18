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



#include "cu_esp.h"
#include "cu_types.h"

#include <string.h>
#include <stdlib.h>
#include <stdint.h>

#if !defined(WIN32) && !defined(_WIN32) && !defined(__CYGWIN__) && !defined(__MINGW32__)
  #include <sys/time.h>
  #include <termios.h>
  #include <fcntl.h>
#endif


#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	#include <winsock2.h>
	#include <ws2tcpip.h>
	#include <iphlpapi.h>
	#include <icmpapi.h>
#else
	#include <errno.h>
	#include <unistd.h>
	#include <sys/ioctl.h>
	#include <netdb.h>
	#include <arpa/inet.h>
	#include <netinet/in.h>
	#include <sys/types.h>
	#include <sys/socket.h>
	#include <poll.h>
	#include <time.h>
	#include <netinet/in.h>
	#include <netinet/ip.h>
	#include <netinet/ip_icmp.h>
	#include <netinet/tcp.h>
#endif

#ifdef __EMSCRIPTEN__
	#include <emscripten/emscripten.h>
	#include <emscripten/threading.h>
#endif

const char *fake_ap_name[] = {
"Linksys01958",
"The Promised LAN!!",
"A Linksys To The Past",
"Put Your Best Port Forward",
"Cats Against Schrodinger",
"Pretty Fly For A Wifi",
"TellMyWifiLoveHer",
"CenturyLink22840",
"LANDownUnder",
"NetGear009",
};

const char *fake_ap_mac[] = {
"02:25:9C:3A:7F:B2",
"02:25:9C:3A:7F:B3",
"02:25:9C:3A:7F:B4",
"02:25:9C:3A:7F:B5",
"02:25:9C:3A:7F:B6",
"02:25:9C:3A:7F:B7",
"02:25:9C:3A:7F:B8",
"02:25:9C:3A:7F:B9",
"02:25:9C:3A:7F:BA",
"02:25:9C:3A:7F:BB",
};

const char *default_sntp_server0 = "cn.ntp.org.cn";
const char *default_sntp_server1 = "ntp.sjtu.edu.cn";
const char *default_sntp_server2 = "us.pool.ntp.org";


uint32 cu_esp_now_ms(void){
#if defined(_WIN32) || defined(WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	return (uint32)GetTickCount();
#elif defined(__EMSCRIPTEN__)
	/* if you have emscripten_get_now(): milliseconds as double */
	return (uint32)emscripten_get_now();
#else
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint32)((uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u);
#endif
}


static inline uint32 cu_esp_ms_since(uint32 start_ms){
	uint32 now = cu_esp_now_ms();
	return (uint32)(now - start_ms); /* wrap-safe for deltas */
}


sint32 cu_esp_init_sockets(void){
	/* close previous raw ping sock if any */
	if(esp_state.ping_sock != ESP_SOCKET_ERROR){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
		closesocket(esp_state.ping_sock);
#else
		close(esp_state.ping_sock);
#endif
		esp_state.ping_sock = ESP_SOCKET_ERROR;
	}

	if(!esp_state.emulation_model)
		return 0;

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	if(!esp_state.winsock_enabled){
		WSADATA wsa;
		if(WSAStartup(MAKEWORD(2,2), &wsa) != 0){
			print_message("ESP ERROR: Winsock 2.2 failed; trying 1.1\n");
			if(WSAStartup(MAKEWORD(1,1), &wsa) != 0){
				print_message("ESP ERROR: WSAStartup failed: %d\n", cu_esp_get_last_error());
				return ESP_SOCKET_ERROR;
			}
		}
		esp_state.winsock_enabled = 1;
	}
#endif

#ifdef __EMSCRIPTEN__
	/* raw ICMP won't work; leave disabled */
	esp_state.ping_sock = ESP_SOCKET_ERROR;
	return 0;
#else
	/* raw sockets require privileges; may fail */
	esp_state.ping_sock = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
	if(esp_state.ping_sock == ESP_SOCKET_ERROR){
		/* not fatal: caller can fall back to TCP simulation */
		/* print_message("ESP: raw ICMP ping unavailable: %d\n", cu_esp_get_last_error()); */
	}
	return 0;
#endif
}


void cu_esp_reset_network(void){
	if(!esp_state.emulation_model)
		return;

	cu_esp_init_sockets(); /* prepare sockets, if necessary(winsock) */
	for(sint32 i=0;i<4;i++){
		esp_state.socks[i] = ESP_INVALID_SOCKET;
		esp_state.proto[i] = ESP_INVALID_SOCKET;
	}

	srand((unsigned int)cu_esp_now_ms());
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
sint32 cu_esp_net_connect(sint8 *hostname, uint32 sock, uint32 port, uint32 type){

print_message("STARTING CONNECTION TO [%s], conn: %d, port: %d, type: %s\n", hostname, sock, port, (type == ESP_PROTO_TCP ? "TCP":"UDP"));

#ifdef __EMSCRIPTEN__
	if(!esp_state.ws_proxy_enabled){
		bridgeSocket = emscripten_init_websocket_to_posix_socket_bridge("ws://localhost:8080");
		// Synchronously wait until connection has been established.
		uint16 readyState = 0;
		do {
			emscripten_websocket_get_ready_state(bridgeSocket, &readyState);
			emscripten_thread_sleep(100);
		} while(readyState == 0);
		esp_state.ws_proxy_enabled = 1;
	}
#endif

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	LPHOSTENT hostEntry;
	hostEntry = gethostbyname((char *)hostname);
	if(!hostEntry){
		print_message("ESP: gethostbyname() failed: %d\n", cu_esp_get_last_error());
		return ESP_INVALID_SOCKET;
	}

	esp_state.socks[sock] = socket(AF_INET,(type & ESP_PROTO_TCP)?SOCK_STREAM:SOCK_DGRAM,(type & ESP_PROTO_TCP)?IPPROTO_TCP:0);

	if(esp_state.socks[sock] == ESP_INVALID_SOCKET){
		print_message("ESP: Failed to create socket: %d\n", cu_esp_get_last_error());
		return ESP_INVALID_SOCKET;
	}

	esp_state.sock_info[sock].sin_family = AF_INET;
	esp_state.sock_info[sock].sin_addr = *((LPIN_ADDR)*hostEntry->h_addr_list);
	esp_state.sock_info[sock].sin_port = htons(port);

	if((connect(esp_state.socks[sock],(LPSOCKADDR)&esp_state.sock_info[sock],sizeof(struct sockaddr))) == ESP_SOCKET_ERROR){
		esp_state.socks[sock] = ESP_INVALID_SOCKET;

		if(cu_esp_get_last_error() == WSAECONNREFUSED){
			print_message("ESP: Remote actively refused connection, wrong port?\n");
			return ESP_INVALID_SOCKET;
		}else{
			print_message("ESP: Failed to connect, timeout or socket error: %d\n",cu_esp_get_last_error());
			return ESP_INVALID_SOCKET;
		}
	}
#else


	/* do things the modern non-depreciated way, now supporting IPv6! */
	char hostport[8];
	sprintf(hostport, "%d", port);
	struct in6_addr host_addr;
	struct addrinfo ahints;
	struct addrinfo *ares = NULL;

	memset(&ahints, 0x00, sizeof(ahints));

	ahints.ai_flags    = AI_NUMERICSERV;

	ahints.ai_family   = AF_UNSPEC;
	ahints.ai_socktype = (type & ESP_PROTO_TCP) ? SOCK_STREAM : SOCK_DGRAM;
	ahints.ai_protocol = (type & ESP_PROTO_TCP) ? IPPROTO_TCP : IPPROTO_UDP;


	sint32 r = inet_pton(AF_INET, (char *)hostname, &host_addr);


	if(r == 1){ /* IPv4 address? */
		ahints.ai_family = AF_INET;
		ahints.ai_flags |= AI_NUMERICHOST;
	}else{ /* prefer IPv6 */
		r = inet_pton(AF_INET6, (char *)hostname, &host_addr);
		if(r == 1){ /* IPv6 address? */
       
			ahints.ai_family = AF_INET6;
			ahints.ai_flags |= AI_NUMERICHOST;
		}
	}

	sint32 rc = getaddrinfo((char *)hostname, hostport, &ahints, &ares);  /* get a linked list of addresses for the hostname */

	if(rc != 0){

		print_message("ESP ERROR: can't find host [%s]: %d\n", (char *)hostname, (int)cu_esp_get_last_error());
		if(rc != EAI_AGAIN)
			print_message("ESP ERROR: getaddrinfo() failed: %d\n", (int)cu_esp_get_last_error());
		return -1;
	}

	struct addrinfo *ares_head = ares;
	do{ /* try each entry in the linked list, hopefully we can connect to one of them... */

		if(esp_state.socks[sock] != ESP_INVALID_SOCKET) /* for some reason need to create a new socket each attempt? */
			close(esp_state.socks[sock]);

		esp_state.socks[sock] = socket(ares->ai_family, ares->ai_socktype, ares->ai_protocol);
		if(esp_state.socks[sock] < 0){
			print_message("ESP ERROR: socket() failed: %d\n", cu_esp_get_last_error());
			return -1;
		}

		rc = connect(esp_state.socks[sock], ares->ai_addr, ares->ai_addrlen);
		if(rc < 0)
			ares = ares->ai_next;
		else
			break;
	}while(ares != NULL);


	if(ares == NULL || rc < 0){
		print_message("ESP ERROR: failed to connect to [%s]\n", (char *)hostname);
		freeaddrinfo(ares_head);
		close(esp_state.socks[sock]);
		esp_state.socks[sock] = ESP_INVALID_SOCKET;
		return ESP_INVALID_SOCKET;
	}

//TODO THIS SEEMS TO BE THE WAY TO DO IT IN EMSCRIPTEN???!?
//fcntl(_data->socket, F_SETFL, O_NONBLOCK);
//https://blog.squareys.de/emscripten-sockets/



#endif
	auint block_mode = 1;
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	if(ioctlsocket(esp_state.socks[sock],FIONBIO,(u_long *)&block_mode) != 0){ print_message("ESP ERROR: failed to set non-blocking mode: %d\n", cu_esp_get_last_error()); /*return ESP_INVALID_SOCKET; */ } //HACK DISABLE RETURN FOR EMSCRIPTEN
#else
	if(ioctl(esp_state.socks[sock],FIONBIO,&block_mode) != 0){ print_message("ESP ERROR: failed to set non-blocking mode: %d\n", cu_esp_get_last_error()); /*return ESP_INVALID_SOCKET; */  }

//	sint8 optval = 1;
//	int optlen = sizeof(sint8);
	//disable Nagles Algorithm
//	if(setsockopt(esp_state.socks[sock],IPPROTO_TCP,TCP_NODELAY,(char *)&optval,optlen) != 0){ print_message("ESP ERROR: failed to set socket option TCP_NODELAY\n"); return ESP_INVALID_SOCKET; }
#endif
	print_message("ESP Connected to [%s] on connection: %d\n", hostname, sock);
	return 0;
}


sint32 cu_esp_listen(uint32 port){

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

	if(sock != ESP_ALL_CONNECTIONS){

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	closesocket(esp_state.socks[sock]);
#else
	close(esp_state.socks[sock]);
#endif
	esp_state.socks[sock] = ESP_INVALID_SOCKET;

	}else{ /* Close all connections */

		for(uint32 i=0;i<4;i++){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
			closesocket(esp_state.socks[i]);
#else
			close(esp_state.socks[i]);
#endif
			esp_state.socks[i] = ESP_INVALID_SOCKET;

		}
	}
}

sint32 cu_esp_get_last_error(void){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	return WSAGetLastError();
#else
	return errno;
#endif
}



sint32 cu_esp_net_send(uint32 sock, sint8 *buf, sint32 len, sint32 flags){
//buf[len] = '\0';

//print_message("SEND() sock: %d, buf[%s], len: %d, flags: %d\n", sock, buf, len, flags);
	if(esp_state.socks[sock] == ESP_SOCKET_ERROR)
		return ESP_SOCKET_ERROR;
	return send(esp_state.socks[sock], (char *)buf, len, flags);
}


sint32 cu_esp_net_recv(uint32 sock, sint8 *buf, sint32 len, sint32 flags){
	/* TODO HANDLE UDP vs TCP differently */
	if(esp_state.socks[sock] == ESP_SOCKET_ERROR)
		return ESP_SOCKET_ERROR;

	return recv(esp_state.socks[sock], (char *)buf, len, flags);
}


#if !defined(WIN32) && !defined(_WIN32) && !defined(__CYGWIN__) && !defined(__MINGW32__)
static uint16 cu_icmp_checksum(const void *data, int len){
	const uint16 *p = (const uint16*)data;
	uint32 sum = 0;

	while(len > 1){
		sum += *p++;
		len -= 2;
	}
	if(len == 1){
		sum += *(const uint8*)p;
	}

	/* fold */
	sum = (sum & 0xFFFF) + (sum >> 16);
	sum = (sum & 0xFFFF) + (sum >> 16);
	return (uint16)(~sum);
}
#endif

static int cu_resolve_ipv4(const char *host, struct in_addr *out_addr){
	if(!host || !host[0] || !out_addr)
		return -1;

	/* try literal first */
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	{
		IN_ADDR a;
		if(InetPtonA(AF_INET, host, &a) == 1){
			out_addr->s_addr = a.S_un.S_addr;
			return 0;
		}
	}
#else
	{
		struct in_addr a;
		if(inet_pton(AF_INET, host, &a) == 1){
			*out_addr = a;
			return 0;
		}
	}
#endif

	/* DNS */
	struct addrinfo hints;
	struct addrinfo *res = NULL;

	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM; /* doesn't matter */
	hints.ai_protocol = 0;

	if(getaddrinfo(host, NULL, &hints, &res) != 0 || !res)
		return -1;

	{
		struct sockaddr_in *sin = (struct sockaddr_in*)res->ai_addr;
		*out_addr = sin->sin_addr;
	}

	freeaddrinfo(res);
	return 0;
}

static sint32 cu_tcp_connect_rtt(const char *host, sint32 timeout_ms){
	struct in_addr addr;
	if(cu_resolve_ipv4(host, &addr))
		return -1;

	/* try 80 then 443 */
	int ports[2] = { 80, 443 };

	for(int pi = 0; pi < 2; pi++){
		int s;
		uint32 start = cu_esp_now_ms();

		s = (int)socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		if(s < 0)
			return -1;

		/* non-blocking */
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
		u_long nb = 1;
		ioctlsocket((SOCKET)s, FIONBIO, &nb);
#else
		int flags = fcntl(s, F_GETFL, 0);
		if(flags >= 0) fcntl(s, F_SETFL, flags | O_NONBLOCK);
#endif

		struct sockaddr_in sa;
		memset(&sa, 0, sizeof(sa));
		sa.sin_family = AF_INET;
		sa.sin_addr = addr;
		sa.sin_port = htons((uint16)ports[pi]);

		int r = connect(s, (struct sockaddr*)&sa, (socklen_t)sizeof(sa));
		if(r == 0){
			/* connected immediately */
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
			closesocket((SOCKET)s);
#else
			close(s);
#endif
			return (sint32)cu_esp_ms_since(start);
		}

		/* wait writable */
		fd_set wfds;
		FD_ZERO(&wfds);
		FD_SET(s, &wfds);

		struct timeval tv;
		tv.tv_sec = timeout_ms / 1000;
		tv.tv_usec = (timeout_ms % 1000) * 1000;

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
		r = select(0, NULL, &wfds, NULL, &tv);
#else
		r = select(s + 1, NULL, &wfds, NULL, &tv);
#endif
		if(r > 0 && FD_ISSET(s, &wfds)){
			int soerr = 0;
			socklen_t slen = (socklen_t)sizeof(soerr);
			getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&soerr, &slen);
			if(soerr == 0){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
				closesocket((SOCKET)s);
#else
				close(s);
#endif
				return (sint32)cu_esp_ms_since(start);
			}
		}

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
		closesocket((SOCKET)s);
#else
		close(s);
#endif
	}

	return -1;
}


/* -------- main entry -------- */

sint32 ping_icmp_raw(const char *host, sint32 timeout_ms, sint32 ttl){
	if(timeout_ms <= 0)
		timeout_ms = 5000;

#if defined(__EMSCRIPTEN__)
	/* no raw ICMP in web sandbox -> TCP connect RTT */
	(void)ttl;
	return cu_tcp_connect_rtt(host, timeout_ms);

#elif defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)

	struct in_addr addr;
	if(cu_resolve_ipv4(host, &addr))
		return -1;

	HANDLE h = IcmpCreateFile();
	if(h == INVALID_HANDLE_VALUE)
		return -1;

	/* payload */
	char payload[32];
	memset(payload, 0xA5, sizeof(payload));

	IP_OPTION_INFORMATION opt;
	memset(&opt, 0, sizeof(opt));
	if(ttl > 0 && ttl < 255)
		opt.Ttl = (uint8)ttl;

	/* reply buffer */
	uint8 reply_buf[sizeof(ICMP_ECHO_REPLY) + sizeof(payload) + 16];
	memset(reply_buf, 0, sizeof(reply_buf));

	DWORD n = IcmpSendEcho(
		h,
		addr.s_addr,
		payload,
		(WORD)sizeof(payload),
		(ttl > 0 ? &opt : NULL),
		reply_buf,
		(DWORD)sizeof(reply_buf),
		(DWORD)timeout_ms
	);

	if(n == 0){
		IcmpCloseHandle(h);
		/* common: IP_REQ_TIMED_OUT etc */
		return -1;
	}

	PICMP_ECHO_REPLY rep = (PICMP_ECHO_REPLY)reply_buf;
	if(rep->Status != IP_SUCCESS){
		IcmpCloseHandle(h);
		return -1;
	}

	sint32 rtt = (sint32)rep->RoundTripTime;
	IcmpCloseHandle(h);
	return rtt;

#else
	/* POSIX: try ICMP "ping socket" first, then raw, else TCP fallback */

	struct in_addr addr;
	if(cu_resolve_ipv4(host, &addr))
		return -1;

	int sock = -1;

	/* Linux may allow this without root depending on ping_group_range */
	sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_ICMP);
	if(sock < 0){
		sock = socket(AF_INET, SOCK_RAW, IPPROTO_ICMP);
	}

	if(sock < 0){
		/* no privilege -> TCP fallback */
		return cu_tcp_connect_rtt(host, timeout_ms);
	}

	/* TTL if requested */
	if(ttl > 0 && ttl < 255){
		int t = ttl;
		setsockopt(sock, IPPROTO_IP, IP_TTL, &t, (socklen_t)sizeof(t));
	}

	/* non-blocking */
	int flags = fcntl(sock, F_GETFL, 0);
	if(flags >= 0) fcntl(sock, F_SETFL, flags | O_NONBLOCK);

	/* build ICMP echo */
	static uint16 seq = 1;
	uint16 id = (uint16)(getpid() & 0xFFFF);

	uint8 pkt[sizeof(struct icmphdr) + 32];
	memset(pkt, 0, sizeof(pkt));

	struct icmphdr *ic = (struct icmphdr*)pkt;
	ic->type = ICMP_ECHO;
	ic->code = 0;
	ic->un.echo.id = htons(id);
	ic->un.echo.sequence = htons(seq++);
	/* payload left as zeros ok */

	ic->checksum = 0;
	ic->checksum = cu_icmp_checksum(pkt, (int)sizeof(pkt));

	struct sockaddr_in dst;
	memset(&dst, 0, sizeof(dst));
	dst.sin_family = AF_INET;
	dst.sin_addr = addr;

	uint32 start = cu_esp_now_ms();

	{
		int r = (int)sendto(sock, pkt, (int)sizeof(pkt), 0, (struct sockaddr*)&dst, (socklen_t)sizeof(dst));
		if(r < 0){
			int e = errno;
			close(sock);
			/* common: EPERM/EACCES -> fallback */
			if(e == EPERM || e == EACCES)
				return cu_tcp_connect_rtt(host, timeout_ms);
			return -1;
		}
	}

	/* wait for reply */
	while(1){
		sint32 elapsed = (sint32)cu_esp_ms_since(start);
		sint32 remain = timeout_ms - elapsed;
		if(remain <= 0){
			close(sock);
			return -1;
		}

		fd_set rfds;
		FD_ZERO(&rfds);
		FD_SET(sock, &rfds);

		struct timeval tv;
		tv.tv_sec = remain / 1000;
		tv.tv_usec = (remain % 1000) * 1000;

		int sr = select(sock + 1, &rfds, NULL, NULL, &tv);
		if(sr <= 0)
			continue;

		uint8 buf[1500];
		struct sockaddr_in src;
		socklen_t sl = (socklen_t)sizeof(src);
		int n = (int)recvfrom(sock, buf, (int)sizeof(buf), 0, (struct sockaddr*)&src, &sl);
		if(n <= 0)
			continue;

		/* packet may include IP header */
		if(n < (int)(sizeof(struct ip) + sizeof(struct icmphdr)))
			continue;

		struct ip *ip = (struct ip*)buf;
		int ip_hl = (int)ip->ip_hl * 4;
		if(n < ip_hl + (int)sizeof(struct icmphdr))
			continue;

		struct icmphdr *ric = (struct icmphdr*)(buf + ip_hl);

		if(ric->type != ICMP_ECHOREPLY)
			continue;

		if(ntohs(ric->un.echo.id) != id)
			continue;

		/* success */
		close(sock);
		return (sint32)cu_esp_ms_since(start);
	}
#endif
}


sint16 cu_esp_ping(const char *host, sint16 timeout_ms, sint16 ttl){
	sint32 rtt = ping_icmp_raw(host, (sint32)timeout_ms, (sint32)ttl);
	if(rtt < 0)
		return (sint16)-1;
	if(rtt > 32767)
		rtt = 32767;
	return (sint16)rtt;
}


sint32 cu_esp_host_serial_start(void){
	if(esp_state.host_serial_port != -1)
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
	cfmakeraw(&port_settings); 
	port_settings.c_cflag = (port_settings.c_cflag & ~(PARENB | CSTOPB | CSIZE)) | CS8 | CLOCAL | CREAD;
	port_settings.c_cc[VMIN] = 0;// block untill n bytes are received
	port_settings.c_cc[VTIME] = 0;// block untill a timer expires (n * 100 mSec.)	
	cfsetispeed(&port_settings, baud);
	cfsetospeed(&port_settings, baud);

	esp_state.host_serial_port = open((char *)esp_state.host_serial_device_name, O_RDWR | O_NOCTTY | O_NDELAY);
	if(esp_state.host_serial_port == -1){
		print_message("ESP ERROR: Host Serial open() for [%s] failed: %d\n", esp_state.host_serial_device_name, (int)cu_esp_get_last_error());
		return ESP_SERIAL_OPEN_ERROR;
	}

	fcntl(esp_state.host_serial_port, F_SETFL, 0); /* blocking reads (VMIN/VTIME control it) */

	tcflush(esp_state.host_serial_port, TCIOFLUSH);
	tcsetattr(esp_state.host_serial_port, TCSANOW, &port_settings);

	baud = original_baud;
#endif

	print_message("ESP Host Serial initialized: [%s] @ %d\n", esp_state.host_serial_device_name, original_baud);

	return 0;
}


void cu_esp_host_serial_end(void){
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	if(esp_state.host_serial_port && esp_state.host_serial_port != INVALID_HANDLE_VALUE){
		CloseHandle(esp_state.host_serial_port);
		esp_state.host_serial_port = 0;
	}
#else
	if(esp_state.host_serial_port != -1){
		close(esp_state.host_serial_port);
		esp_state.host_serial_port = -1;
	}
#endif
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

uint8 cu_esp_host_serial_read(void){
	uint8 c = 0;

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	DWORD received = 0;
	BOOL success = ReadFile(esp_state.host_serial_port, &c, 1, &received, NULL);
	if(!success)
		return 0;
	if(received != 1)
		return 0;
#else
	ssize_t received = read(esp_state.host_serial_port, &c, 1);
	if(received != 1)
		return 0;
#endif

	return c;
}


auint cu_esp_host_serial_rx_bytes_ready(void){ /* this is inefficient, should just try to read a byte, buffer and flag if it's pre-read, then serve it next... */
//printf("CHECKED HOST SERIAL RX READY\n");
//return 1;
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


void cu_esp_reset_factory(void){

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



void cu_esp_save_config(void){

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


auint cu_esp_load_config(void){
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
		}else if(sscanf(buf, " UartPlayback = \"%u\" ", &esp_state.uart_playback)){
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
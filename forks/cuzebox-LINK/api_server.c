#include "api_server.h"

#ifdef ENABLE_API_SERVER

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <errno.h>
#include "mainui.h"
#include "cu_ctr.h"

extern Uint32 SDL_GetTicks(void);

#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET api_socket_t;
#define API_INVALID_SOCKET INVALID_SOCKET
#define API_CLOSESOCK closesocket
#else
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/ioctl.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
typedef int api_socket_t;
#define API_INVALID_SOCKET (-1)
#define API_CLOSESOCK close
#endif

#define API_RX_CAP 8192U
#define API_TX_CAP 65536U
#define API_INPUT_PORTS 2U
#define API_INPUT_QUEUE_CAP 64U
#define API_MAX_READ_LEN 256U
#define API_RETRY_MS 1000U

#define API_WAIT_NONE 0U
#define API_WAIT_FRAME 1U
#define API_WAIT_MEM 2U

#define API_WAIT_OP_EQ 0U
#define API_WAIT_OP_NE 1U
#define API_WAIT_OP_LT 2U
#define API_WAIT_OP_LE 3U
#define API_WAIT_OP_GT 4U
#define API_WAIT_OP_GE 5U
#define API_WAIT_OP_AND 6U

/*
** The API server is deliberately frame-oriented rather than instruction-
** oriented. This keeps the off-path cheap: when the feature is compiled in but
** disabled at runtime, the main loop pays only a tiny top-level branch. When
** enabled, all work is contained to the once-per-loop socket tick plus explicit
** frame begin/end hooks for input injection and bounded run control.
*/

typedef struct{
	auint buttons;
	auint frames;
} api_input_step_t;

typedef struct{
	boole active;
	auint buttons;
	auint frames_remaining;
	api_input_step_t queue[API_INPUT_QUEUE_CAP];
	auint queue_pos;
	auint queue_len;
} api_input_override_t;

typedef struct{
	boole active;
	auint type;
	uint32 start_frame;
	uint32 timeout_frames;
	uint32 frame_target;
	auint region;
	auint addr;
	auint op;
	auint value;
} api_wait_state_t;

typedef struct{
	boole enabled;
	boole wsa_started;
	auint port;
	uint32 retry_at_ms;
	api_socket_t listen_sock;
	api_socket_t client_sock;
	char rx_buf[API_RX_CAP];
	auint rx_len;
	char tx_buf[API_TX_CAP];
	auint tx_len;
	auint tx_off;
	uint32 run_frames_remaining;
	api_input_override_t input[API_INPUT_PORTS];
	api_wait_state_t wait;
} api_server_state_t;

static api_server_state_t api_state = {
	FALSE,
	FALSE,
	API_SERVER_DEFAULT_PORT,
	0U,
	API_INVALID_SOCKET,
	API_INVALID_SOCKET,
	{0},
	0U,
	{0},
	0U,
	0U,
	0U,
	{{FALSE,0U,0U,{{0U,0U}},0U,0U},{FALSE,0U,0U,{{0U,0U}},0U,0U}},
	{FALSE,API_WAIT_NONE,0U,0U,0U,0U,0U,API_WAIT_OP_EQ,0U}
};

static void api_close_client(void)
{
	boole had_client = (api_state.client_sock != API_INVALID_SOCKET);
	if (api_state.client_sock != API_INVALID_SOCKET){
		API_CLOSESOCK(api_state.client_sock);
		api_state.client_sock = API_INVALID_SOCKET;
	}
	api_state.rx_len = 0U;
	api_state.tx_len = 0U;
	api_state.tx_off = 0U;
	api_wait_clear();
	if (had_client){
		mainui_system_message("API CLIENT DISCONNECTED");
	}
}

static void api_close_listener(void)
{
	if (api_state.listen_sock != API_INVALID_SOCKET){
		API_CLOSESOCK(api_state.listen_sock);
		api_state.listen_sock = API_INVALID_SOCKET;
	}
}

static void api_wait_clear(void)
{
	api_state.wait.active = FALSE;
	api_state.wait.type = API_WAIT_NONE;
	api_state.wait.start_frame = 0U;
	api_state.wait.timeout_frames = 0U;
	api_state.wait.frame_target = 0U;
	api_state.wait.region = 0U;
	api_state.wait.addr = 0U;
	api_state.wait.op = API_WAIT_OP_EQ;
	api_state.wait.value = 0U;
}

static void api_input_player_clear(auint player)
{
	if (player >= API_INPUT_PORTS){ return; }
	api_state.input[player].active = FALSE;
	api_state.input[player].buttons = 0U;
	api_state.input[player].frames_remaining = 0U;
	api_state.input[player].queue_pos = 0U;
	api_state.input[player].queue_len = 0U;
		cu_ctr_setsnes(player, 0U);
}

static void api_input_clear_all(void)
{
	auint i;
	for (i = 0U; i < API_INPUT_PORTS; ++i){
		api_input_player_clear(i);
	}
}

static void api_trim(char* s)
{
	char* e;
	if (s == NULL){ return; }
	while ((*s != 0) && isspace((unsigned char)*s)){
		memmove(s, s + 1, strlen(s));
	}
	e = s + strlen(s);
	while ((e > s) && isspace((unsigned char)e[-1])){
		--e;
	}
	*e = 0;
}

static char* api_next_token(char** psrc)
{
	char* s;
	char* t;
	if ((psrc == NULL) || (*psrc == NULL)){ return NULL; }
	s = *psrc;
	while ((*s != 0) && isspace((unsigned char)*s)){ ++s; }
	if (*s == 0){ *psrc = s; return NULL; }
	t = s;
	while ((*t != 0) && !isspace((unsigned char)*t)){ ++t; }
	if (*t != 0){ *t = 0; ++t; }
	*psrc = t;
	return s;
}

static boole api_socket_set_nonblock(api_socket_t s)
{
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	u_long mode = 1UL;
	return (ioctlsocket(s, FIONBIO, &mode) == 0) ? TRUE : FALSE;
#else
	sint32 fl = fcntl(s, F_GETFL, 0);
	if (fl < 0){ return FALSE; }
	return (fcntl(s, F_SETFL, fl | O_NONBLOCK) == 0) ? TRUE : FALSE;
#endif
}

static boole api_would_block(void)
{
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	sint32 e = WSAGetLastError();
	return (e == WSAEWOULDBLOCK) ? TRUE : FALSE;
#else
	return ((errno == EAGAIN) || (errno == EWOULDBLOCK)) ? TRUE : FALSE;
#endif
}

static void api_json_escape_append(char* dst, auint cap, auint* pos, char const* src)
{
	char c;
	while ((src != NULL) && ((c = *src++) != 0)){
		if ((*pos + 2U) >= cap){ return; }
		switch (c){
			case '\\': case '"':
				dst[(*pos)++] = '\\';
				dst[(*pos)++] = c;
				break;
			case '\n':
				dst[(*pos)++] = '\\';
				dst[(*pos)++] = 'n';
				break;
			case '\r':
				dst[(*pos)++] = '\\';
				dst[(*pos)++] = 'r';
				break;
			case '\t':
				dst[(*pos)++] = '\\';
				dst[(*pos)++] = 't';
				break;
			default:
				if ((unsigned char)c < 0x20U){
					char tmp[8];
					snprintf(tmp, sizeof(tmp), "\\u%04X", (unsigned)((unsigned char)c));
					if ((*pos + strlen(tmp)) >= cap){ return; }
					memcpy(dst + *pos, tmp, strlen(tmp));
					*pos += (auint)strlen(tmp);
				}else{
					dst[(*pos)++] = c;
				}
				break;
		}
	}
	dst[*pos] = 0;
}

static void api_queue_json(char const* json)
{
	size_t len;
	if ((json == NULL) || (api_state.client_sock == API_INVALID_SOCKET)){ return; }
	len = strlen(json);
	if ((api_state.tx_len + (auint)len + 1U) >= API_TX_CAP){
		api_close_client();
		return;
	}
	memcpy(api_state.tx_buf + api_state.tx_len, json, len);
	api_state.tx_len += (auint)len;
	api_state.tx_buf[api_state.tx_len++] = '\n';
}

static void api_reply_ok_simple(char const* extra)
{
	char buf[512];
	if ((extra != NULL) && (extra[0] != 0)){
		snprintf(buf, sizeof(buf), "{\"ok\":1,%s}", extra);
	}else{
		snprintf(buf, sizeof(buf), "{\"ok\":1}");
	}
	api_queue_json(buf);
}

static void api_reply_error(char const* message)
{
	char buf[512];
	auint pos = 0U;
	char const* prefix = "\"ok\":0,\"error\":\"";
	buf[pos++] = '{';
	memcpy(buf + pos, prefix, strlen(prefix)); pos += (auint)strlen(prefix);
	api_json_escape_append(buf, sizeof(buf), &pos, (message == NULL) ? "error" : message);
	if ((pos + 3U) < sizeof(buf)){
		buf[pos++] = '"';
		buf[pos++] = '}';
		buf[pos] = 0;
	}
	api_queue_json(buf);
}

static auint api_parse_region(char const* s)
{
	if (s == NULL){ return 0xFFFFFFFFU; }
	if ((strcmp(s, "SRAM") == 0) || (strcmp(s, "sram") == 0)){ return MAINUI_DBG_MEM_SRAM; }
	if ((strcmp(s, "SPIRAM") == 0) || (strcmp(s, "spiram") == 0)){ return MAINUI_DBG_MEM_SPIRAM; }
	if ((strcmp(s, "EEPROM") == 0) || (strcmp(s, "eeprom") == 0)){ return MAINUI_DBG_MEM_EEPROM; }
	if ((strcmp(s, "FLASH") == 0) || (strcmp(s, "flash") == 0)){ return MAINUI_DBG_MEM_FLASH; }
	if ((strcmp(s, "IO") == 0) || (strcmp(s, "io") == 0)){ return 0xFFFFFFFEU; }
	return 0xFFFFFFFFU;
}

static char const* api_region_name(auint region)
{
	if (region == MAINUI_DBG_MEM_SRAM){ return "SRAM"; }
	if (region == MAINUI_DBG_MEM_SPIRAM){ return "SPIRAM"; }
	if (region == MAINUI_DBG_MEM_EEPROM){ return "EEPROM"; }
	if (region == MAINUI_DBG_MEM_FLASH){ return "FLASH"; }
	if (region == 0xFFFFFFFEU){ return "IO"; }
	return "UNKNOWN";
}

static auint api_region_size(auint region)
{
	return (region == 0xFFFFFFFEU) ? 0x100U : mainui_debug_get_mem_region_size(region);
}

static auint api_region_read(auint region, auint addr)
{
	return (region == 0xFFFFFFFEU) ? mainui_debug_get_io_byte(addr) : mainui_debug_get_mem_region_byte(region, addr);
}

static void api_region_write(auint region, auint addr, auint value)
{
	if (region == 0xFFFFFFFEU){
		mainui_debug_set_io_byte(addr, value);
	}else{
		mainui_debug_set_mem_region_byte(region, addr, value);
	}
}

static auint api_parse_wait_op(char const* s)
{
	if (s == NULL){ return 0xFFFFFFFFU; }
	if (strcmp(s, "==") == 0){ return API_WAIT_OP_EQ; }
	if (strcmp(s, "!=") == 0){ return API_WAIT_OP_NE; }
	if (strcmp(s, "<") == 0){ return API_WAIT_OP_LT; }
	if (strcmp(s, "<=") == 0){ return API_WAIT_OP_LE; }
	if (strcmp(s, ">") == 0){ return API_WAIT_OP_GT; }
	if (strcmp(s, ">=") == 0){ return API_WAIT_OP_GE; }
	if (strcmp(s, "&") == 0){ return API_WAIT_OP_AND; }
	return 0xFFFFFFFFU;
}

static boole api_wait_compare(auint op, auint lhs, auint rhs)
{
	switch (op){
		case API_WAIT_OP_EQ: return (lhs == rhs) ? TRUE : FALSE;
		case API_WAIT_OP_NE: return (lhs != rhs) ? TRUE : FALSE;
		case API_WAIT_OP_LT: return (lhs < rhs) ? TRUE : FALSE;
		case API_WAIT_OP_LE: return (lhs <= rhs) ? TRUE : FALSE;
		case API_WAIT_OP_GT: return (lhs > rhs) ? TRUE : FALSE;
		case API_WAIT_OP_GE: return (lhs >= rhs) ? TRUE : FALSE;
		case API_WAIT_OP_AND: return ((lhs & rhs) != 0U) ? TRUE : FALSE;
		default: return FALSE;
	}
}

static boole api_wait_mem_current(auint* out_value)
{
	auint size;
	auint cur;
	if ((!api_state.wait.active) || (api_state.wait.type != API_WAIT_MEM)){ return FALSE; }
	size = api_region_size(api_state.wait.region);
	if (api_state.wait.addr >= size){ return FALSE; }
	cur = api_region_read(api_state.wait.region, api_state.wait.addr) & 0xFFFFU;
	if (out_value != NULL){ *out_value = cur; }
	return api_wait_compare(api_state.wait.op, cur, api_state.wait.value);
}

static void api_wait_reply_frame(boole timeout)
{
	char buf[256];
	snprintf(buf, sizeof(buf),
		"{\"ok\":1,\"wait\":\"frame\",\"frame\":%u,\"target\":%u,\"timeout\":%u}",
		(unsigned)mainui_get_frame_counter(),
		(unsigned)api_state.wait.frame_target,
		(unsigned)(timeout ? 1U : 0U));
	api_queue_json(buf);
	api_wait_clear();
}

static void api_wait_reply_mem(boole timeout, auint current)
{
	char buf[320];
	snprintf(buf, sizeof(buf),
		"{\"ok\":1,\"wait\":\"mem\",\"region\":\"%s\",\"addr\":%u,\"value\":%u,\"expect\":%u,\"frame\":%u,\"timeout\":%u}",
		api_region_name(api_state.wait.region),
		(unsigned)api_state.wait.addr,
		(unsigned)current,
		(unsigned)api_state.wait.value,
		(unsigned)mainui_get_frame_counter(),
		(unsigned)(timeout ? 1U : 0U));
	api_queue_json(buf);
	api_wait_clear();
}

static void api_wait_check_now(void)
{
	uint32 frame_now;
	auint current;
	if (!api_state.wait.active){ return; }
	frame_now = mainui_get_frame_counter();
	if (api_state.wait.type == API_WAIT_FRAME){
		if (frame_now >= api_state.wait.frame_target){
			api_wait_reply_frame(FALSE);
			return;
		}
		if ((api_state.wait.timeout_frames != 0U) && ((frame_now - api_state.wait.start_frame) >= api_state.wait.timeout_frames)){
			api_wait_reply_frame(TRUE);
			return;
		}
	}else if (api_state.wait.type == API_WAIT_MEM){
		if (api_wait_mem_current(&current)){
			api_wait_reply_mem(FALSE, current);
			return;
		}
		if ((api_state.wait.timeout_frames != 0U) && ((frame_now - api_state.wait.start_frame) >= api_state.wait.timeout_frames)){
			current = api_region_read(api_state.wait.region, api_state.wait.addr) & 0xFFFFU;
			api_wait_reply_mem(TRUE, current);
			return;
		}
	}
}

static void api_input_prime_slot(auint player)
{
	api_input_override_t* slot;
	if (player >= API_INPUT_PORTS){ return; }
	slot = &api_state.input[player];
	if (slot->active){ return; }
	while (slot->queue_pos < slot->queue_len){
		auint idx = slot->queue_pos++;
		if (slot->queue[idx].frames == 0U){ continue; }
		slot->active = TRUE;
		slot->buttons = slot->queue[idx].buttons;
		slot->frames_remaining = slot->queue[idx].frames;
		break;
	}
	if (slot->queue_pos >= slot->queue_len){
		slot->queue_pos = 0U;
		slot->queue_len = 0U;
	}
}

static void api_handle_get_rom_info(void)
{
	char buf[2048];
	auint pos = 0U;
	char const* path = mainui_get_loaded_rom_path();
	char const* name = mainui_get_current_rom_name();
	char const* author = mainui_get_current_rom_author();
	pos += (auint)snprintf(buf + pos, sizeof(buf) - pos, "{\"ok\":1,\"name\":\"");
	api_json_escape_append(buf, sizeof(buf), &pos, name);
	pos += (auint)snprintf(buf + pos, sizeof(buf) - pos, "\",\"path\":\"");
	api_json_escape_append(buf, sizeof(buf), &pos, (path != NULL) ? path : "");
	pos += (auint)snprintf(buf + pos, sizeof(buf) - pos, "\",\"author\":\"");
	api_json_escape_append(buf, sizeof(buf), &pos, author);
	pos += (auint)snprintf(buf + pos, sizeof(buf) - pos,
		"\",\"year\":%u,\"is_uze\":%u,\"crc32\":%u,\"frame\":%u}",
		(unsigned)mainui_get_current_rom_year(),
		(unsigned)(mainui_get_current_rom_is_uze() ? 1U : 0U),
		(unsigned)mainui_get_current_rom_crc32(),
		(unsigned)mainui_get_frame_counter());
	api_queue_json(buf);
}

static void api_handle_get_state(void)
{
	char buf[512];
	snprintf(buf, sizeof(buf),
		"{\"ok\":1,\"paused\":%u,\"frame\":%u,\"run_frames_remaining\":%u,\"api_enabled\":%u,\"api_port\":%u}",
		(unsigned)(mainui_debug_is_paused() ? 1U : 0U),
		(unsigned)mainui_get_frame_counter(),
		(unsigned)api_state.run_frames_remaining,
		(unsigned)(api_state.enabled ? 1U : 0U),
		(unsigned)api_state.port);
	api_queue_json(buf);
}

static void api_handle_get_frame(void)
{
	char buf[128];
	snprintf(buf, sizeof(buf), "{\"ok\":1,\"frame\":%u}", (unsigned)mainui_get_frame_counter());
	api_queue_json(buf);
}

static void api_handle_read_regs(void)
{
	char buf[4096];
	auint pos = 0U;
	auint i;
	mainui_debug_cpu_t cpu;
	mainui_debug_get_cpu(&cpu);
	pos += (auint)snprintf(buf + pos, sizeof(buf) - pos,
		"{\"ok\":1,\"pc\":%u,\"cycle\":%u,\"sp\":%u,\"row_pulse\":%u,\"sreg\":%u,\"regs\":[",
		(unsigned)cpu.pc,
		(unsigned)cpu.cycle,
		(unsigned)cpu.sp,
		(unsigned)cpu.row_pulse,
		(unsigned)cpu.sreg);
	for (i = 0U; i < 32U; ++i){
		pos += (auint)snprintf(buf + pos, sizeof(buf) - pos, "%s%u", (i == 0U) ? "" : ",", (unsigned)cpu.regs[i]);
	}
	pos += (auint)snprintf(buf + pos, sizeof(buf) - pos, "]}");
	api_queue_json(buf);
}

static void api_handle_read_mem(char* rest)
{
	char* tok;
	auint region;
	auint addr;
	auint len = 1U;
	auint size;
	auint i;
	char buf[4096];
	auint pos = 0U;
	if (rest == NULL){ api_reply_error("READ_MEM needs region and address"); return; }
	tok = api_next_token(&rest);
	if (tok == NULL){ api_reply_error("READ_MEM needs region"); return; }
	region = api_parse_region(tok);
	if (region == 0xFFFFFFFFU){ api_reply_error("Unknown region"); return; }
	tok = api_next_token(&rest);
	if (tok == NULL){ api_reply_error("READ_MEM needs address"); return; }
	addr = (auint)strtoul(tok, NULL, 0);
	tok = api_next_token(&rest);
	if (tok != NULL){ len = (auint)strtoul(tok, NULL, 0); }
	if (len == 0U){ len = 1U; }
	if (len > API_MAX_READ_LEN){ len = API_MAX_READ_LEN; }
	size = api_region_size(region);
	if (addr >= size){ api_reply_error("Address out of range"); return; }
	if ((addr + len) > size){ len = size - addr; }
	pos += (auint)snprintf(buf + pos, sizeof(buf) - pos,
		"{\"ok\":1,\"addr\":%u,\"len\":%u,\"values\":[",
		(unsigned)addr,
		(unsigned)len);
	for (i = 0U; i < len; ++i){
		auint v = api_region_read(region, addr + i);
		pos += (auint)snprintf(buf + pos, sizeof(buf) - pos, "%s%u", (i == 0U) ? "" : ",", (unsigned)(v & 0xFFU));
	}
	pos += (auint)snprintf(buf + pos, sizeof(buf) - pos, "]}");
	api_queue_json(buf);
}

static void api_handle_set_input(char* rest)
{
	char* tok;
	auint player;
	auint buttons;
	auint frames;
	if (rest == NULL){ api_reply_error("SET_INPUT needs player mask frames"); return; }
	tok = api_next_token(&rest);
	if (tok == NULL){ api_reply_error("SET_INPUT needs player"); return; }
	player = (auint)strtoul(tok, NULL, 0);
	if (player >= API_INPUT_PORTS){ api_reply_error("Player out of range"); return; }
	tok = api_next_token(&rest);
	if (tok == NULL){ api_reply_error("SET_INPUT needs mask"); return; }
	buttons = (auint)strtoul(tok, NULL, 0);
	tok = api_next_token(&rest);
	if (tok == NULL){ api_reply_error("SET_INPUT needs frame count"); return; }
	frames = (auint)strtoul(tok, NULL, 0);
	api_input_player_clear(player);
	api_state.input[player].active = (frames != 0U) ? TRUE : FALSE;
	api_state.input[player].buttons = buttons;
	api_state.input[player].frames_remaining = frames;
	if (frames == 0U){ cu_ctr_setsnes(player, 0U); }
	api_reply_ok_simple(NULL);
}

static void api_handle_queue_input(char* rest)
{
	char* tok;
	auint player;
	api_input_override_t* slot;
	if (rest == NULL){ api_reply_error("QUEUE_INPUT needs player and mask/frame pairs"); return; }
	tok = api_next_token(&rest);
	if (tok == NULL){ api_reply_error("QUEUE_INPUT needs player"); return; }
	player = (auint)strtoul(tok, NULL, 0);
	if (player >= API_INPUT_PORTS){ api_reply_error("Player out of range"); return; }
	slot = &api_state.input[player];
	while ((tok = api_next_token(&rest)) != NULL){
		auint buttons;
		auint frames;
		char* tframes;
		if (slot->queue_len >= API_INPUT_QUEUE_CAP){ api_reply_error("QUEUE_INPUT full"); return; }
		buttons = (auint)strtoul(tok, NULL, 0);
		tframes = api_next_token(&rest);
		if (tframes == NULL){ api_reply_error("QUEUE_INPUT needs mask/frame pairs"); return; }
		frames = (auint)strtoul(tframes, NULL, 0);
		slot->queue[slot->queue_len].buttons = buttons;
		slot->queue[slot->queue_len].frames = frames;
		slot->queue_len++;
	}
	{
		char extra[96];
		snprintf(extra, sizeof(extra), ""player":%u,"queued":%u", (unsigned)player, (unsigned)(slot->queue_len - slot->queue_pos));
		api_reply_ok_simple(extra);
	}
}

static void api_handle_clear_input(char* rest)
{
	char* tok;
	auint player;
	if (rest == NULL){ api_reply_error("CLEAR_INPUT needs player"); return; }
	tok = api_next_token(&rest);
	if (tok == NULL){ api_reply_error("CLEAR_INPUT needs player"); return; }
	player = (auint)strtoul(tok, NULL, 0);
	if (player >= API_INPUT_PORTS){ api_reply_error("Player out of range"); return; }
	api_input_player_clear(player);
	api_reply_ok_simple(NULL);
}

static void api_handle_run_frames(char* rest)
{
	char* tok;
	auint frames;
	if (rest == NULL){ api_reply_error("RUN_FRAMES needs count"); return; }
	tok = api_next_token(&rest);
	if (tok == NULL){ api_reply_error("RUN_FRAMES needs count"); return; }
	frames = (auint)strtoul(tok, NULL, 0);
	api_state.run_frames_remaining = (uint32)frames;
	if (frames != 0U){
		mainui_debug_set_paused(FALSE);
	}
	{
		char extra[64];
		snprintf(extra, sizeof(extra), ""run_frames_remaining":%u", (unsigned)api_state.run_frames_remaining);
		api_reply_ok_simple(extra);
	}
}

static void api_handle_wait_frame(char* rest)
{
	char* tok;
	uint32 target;
	uint32 timeout = 0U;
	if (api_state.wait.active){ api_reply_error("Another WAIT command is already pending"); return; }
	if (rest == NULL){ api_reply_error("WAIT_FRAME needs target frame"); return; }
	tok = api_next_token(&rest);
	if (tok == NULL){ api_reply_error("WAIT_FRAME needs target frame"); return; }
	target = (uint32)strtoul(tok, NULL, 0);
	tok = api_next_token(&rest);
	if (tok != NULL){ timeout = (uint32)strtoul(tok, NULL, 0); }
	if (mainui_get_frame_counter() >= target){
		char buf[128];
		snprintf(buf, sizeof(buf), "{\"ok\":1,\"wait\":\"frame\",\"frame\":%u,\"target\":%u,\"timeout\":0}",
			(unsigned)mainui_get_frame_counter(), (unsigned)target);
		api_queue_json(buf);
		return;
	}
	api_state.wait.active = TRUE;
	api_state.wait.type = API_WAIT_FRAME;
	api_state.wait.start_frame = mainui_get_frame_counter();
	api_state.wait.timeout_frames = timeout;
	api_state.wait.frame_target = target;
}

static void api_handle_wait_mem(char* rest)
{
	char* tok;
	auint region;
	auint addr;
	auint op;
	auint value;
	uint32 timeout = 0U;
	auint current;
	if (api_state.wait.active){ api_reply_error("Another WAIT command is already pending"); return; }
	if (rest == NULL){ api_reply_error("WAIT_MEM needs region addr op value [timeout]"); return; }
	tok = api_next_token(&rest);
	if (tok == NULL){ api_reply_error("WAIT_MEM needs region"); return; }
	region = api_parse_region(tok);
	if (region == 0xFFFFFFFFU){ api_reply_error("Unknown region"); return; }
	tok = api_next_token(&rest);
	if (tok == NULL){ api_reply_error("WAIT_MEM needs address"); return; }
	addr = (auint)strtoul(tok, NULL, 0);
	if (addr >= api_region_size(region)){ api_reply_error("Address out of range"); return; }
	tok = api_next_token(&rest);
	if (tok == NULL){ api_reply_error("WAIT_MEM needs operator"); return; }
	op = api_parse_wait_op(tok);
	if (op == 0xFFFFFFFFU){ api_reply_error("Unknown WAIT_MEM operator"); return; }
	tok = api_next_token(&rest);
	if (tok == NULL){ api_reply_error("WAIT_MEM needs value"); return; }
	value = (auint)strtoul(tok, NULL, 0) & 0xFFFFU;
	tok = api_next_token(&rest);
	if (tok != NULL){ timeout = (uint32)strtoul(tok, NULL, 0); }
	api_state.wait.active = TRUE;
	api_state.wait.type = API_WAIT_MEM;
	api_state.wait.start_frame = mainui_get_frame_counter();
	api_state.wait.timeout_frames = timeout;
	api_state.wait.region = region;
	api_state.wait.addr = addr;
	api_state.wait.op = op;
	api_state.wait.value = value;
	if (api_wait_mem_current(&current)){
		api_wait_reply_mem(FALSE, current);
	}
}

static void api_handle_read_symbol(char* rest)
{
	char* tok;
	auint kind;
	auint addr;
	char buf[512];
	auint pos = 0U;
	if (rest == NULL){ api_reply_error("READ_SYMBOL needs a name"); return; }
	tok = api_next_token(&rest);
	if (tok == NULL){ api_reply_error("READ_SYMBOL needs a name"); return; }
	if (!mainui_debug_find_symbol(tok, &kind, &addr)){
		api_reply_error("Symbol not found");
		return;
	}
	pos += (auint)snprintf(buf + pos, sizeof(buf) - pos, "{\"ok\":1,\"name\":\"");
	api_json_escape_append(buf, sizeof(buf), &pos, tok);
	if (kind == MAINUI_DBG_SYMBOL_PROG){
		pos += (auint)snprintf(buf + pos, sizeof(buf) - pos, "\",\"kind\":\"prog\",\"addr\":%u,\"value\":%u}", (unsigned)addr, (unsigned)mainui_debug_get_prog_word(addr));
	}else{
		auint region = (addr < 0x100U) ? 0xFFFFFFFEU : MAINUI_DBG_MEM_SRAM;
		auint value = api_region_read(region, addr) & 0xFFU;
		pos += (auint)snprintf(buf + pos, sizeof(buf) - pos, "\",\"kind\":\"data\",\"region\":\"%s\",\"addr\":%u,\"value\":%u}", api_region_name(region), (unsigned)addr, (unsigned)value);
	}
	api_queue_json(buf);
}

static void api_handle_write_symbol(char* rest)
{
	char* tok;
	char symname[128];
	auint kind;
	auint addr;
	auint value;
	auint region;
	if (rest == NULL){ api_reply_error("WRITE_SYMBOL needs name and value"); return; }
	tok = api_next_token(&rest);
	if (tok == NULL){ api_reply_error("WRITE_SYMBOL needs name"); return; }
	main_copy_str(symname, sizeof(symname), tok);
	if (!mainui_debug_find_symbol(tok, &kind, &addr)){
		api_reply_error("Symbol not found");
		return;
	}
	if (kind != MAINUI_DBG_SYMBOL_DATA){ api_reply_error("WRITE_SYMBOL only supports data/io symbols"); return; }
	{
		char* tval = api_next_token(&rest);
		if (tval == NULL){ api_reply_error("WRITE_SYMBOL needs value"); return; }
		value = (auint)strtoul(tval, NULL, 0) & 0xFFU;
	}
	region = (addr < 0x100U) ? 0xFFFFFFFEU : MAINUI_DBG_MEM_SRAM;
	api_region_write(region, addr, value);
	{
		char extra[256];
		snprintf(extra, sizeof(extra), "\"name\":\"%s\",\"region\":\"%s\",\"addr\":%u,\"value\":%u", symname, api_region_name(region), (unsigned)addr, (unsigned)value);
		api_reply_ok_simple(extra);
	}
}

static void api_handle_screenshot(char* rest)
{
	char pathbuf[APPCFG_PATH_MAX + 96U];
	char buf[512];
	auint pos = 0U;
	if (rest != NULL){ api_trim(rest); }
	if ((rest == NULL) || (rest[0] == 0)){
		if (!mainui_save_screenshot_auto(pathbuf, (auint)sizeof(pathbuf))){ api_reply_error("Failed to save screenshot"); return; }
	}else{
		if (!mainui_save_screenshot_file(rest)){ api_reply_error("Failed to save screenshot"); return; }
		main_copy_str(pathbuf, sizeof(pathbuf), rest);
	}
	pos += (auint)snprintf(buf + pos, sizeof(buf) - pos, "{\"ok\":1,\"path\":\"");
	api_json_escape_append(buf, sizeof(buf), &pos, pathbuf);
	pos += (auint)snprintf(buf + pos, sizeof(buf) - pos, "\"}");
	api_queue_json(buf);
}

static void api_handle_load_rom(char* rest)
{
	char* tok;
	boole run_after = FALSE;
	if (rest == NULL){ api_reply_error("LOAD_ROM needs WAIT/RUN and a path"); return; }
	tok = api_next_token(&rest);
	if (tok == NULL){ api_reply_error("LOAD_ROM needs WAIT/RUN and a path"); return; }
	if ((strcmp(tok, "RUN") == 0) || (strcmp(tok, "run") == 0)){
		run_after = TRUE;
	}else if ((strcmp(tok, "WAIT") == 0) || (strcmp(tok, "wait") == 0)){
		run_after = FALSE;
	}else{
		api_reply_error("LOAD_ROM mode must be WAIT or RUN");
		return;
	}
	api_trim(rest);
	if ((rest == NULL) || (rest[0] == 0)){
		api_reply_error("LOAD_ROM needs a path");
		return;
	}
	if (!mainui_load_rom_file(rest)){
		api_reply_error("Failed to load ROM");
		return;
	}
	api_state.run_frames_remaining = 0U;
	api_wait_clear();
	api_input_clear_all();
	mainui_debug_set_paused(run_after ? FALSE : TRUE);
	api_reply_ok_simple("\"loaded\":1");
}

static void api_handle_help(void)
{
	api_queue_json("{\"ok\":1,\"commands\":[\"PING\",\"HELP\",\"GET_ROM_INFO\",\"GET_STATE\",\"GET_FRAME\",\"READ_REGS\",\"GET_DEBUG_INFO\",\"READ_MEM <REGION> <ADDR> [LEN]\",\"READ_SYMBOL <NAME>\",\"WRITE_SYMBOL <NAME> <VALUE>\",\"WAIT_FRAME <TARGET> [TIMEOUT_FRAMES]\",\"WAIT_MEM <REGION> <ADDR> <OP> <VALUE> [TIMEOUT_FRAMES]\",\"SET_INPUT <PLAYER> <MASK> <FRAMES>\",\"QUEUE_INPUT <PLAYER> <MASK> <FRAMES> [MASK FRAMES]...\",\"CLEAR_INPUT <PLAYER>\",\"RUN_FRAMES <COUNT>\",\"LOAD_ROM WAIT|RUN <PATH>\",\"SCREENSHOT [PATH]\",\"PAUSE\",\"RESUME\",\"STEP_FRAME\",\"RESET\",\"QUIT\"]}");
}

static void api_process_command(char* line)
{
	char* rest = line;
	char* cmd = api_next_token(&rest);
	if (cmd == NULL){ return; }
	if ((strcmp(cmd, "PING") == 0) || (strcmp(cmd, "ping") == 0)){
		api_reply_ok_simple("\"reply\":\"PONG\"");
	}else if ((strcmp(cmd, "HELP") == 0) || (strcmp(cmd, "help") == 0)){
		api_handle_help();
	}else if ((strcmp(cmd, "GET_ROM_INFO") == 0) || (strcmp(cmd, "get_rom_info") == 0)){
		api_handle_get_rom_info();
	}else if ((strcmp(cmd, "GET_STATE") == 0) || (strcmp(cmd, "get_state") == 0)){
		api_handle_get_state();
	}else if ((strcmp(cmd, "GET_FRAME") == 0) || (strcmp(cmd, "get_frame") == 0)){
		api_handle_get_frame();
	}else if ((strcmp(cmd, "WAIT_FRAME") == 0) || (strcmp(cmd, "wait_frame") == 0)){
		api_handle_wait_frame(rest);
	}else if ((strcmp(cmd, "READ_REGS") == 0) || (strcmp(cmd, "read_regs") == 0) || (strcmp(cmd, "GET_DEBUG_INFO") == 0) || (strcmp(cmd, "get_debug_info") == 0)){
		api_handle_read_regs();
	}else if ((strcmp(cmd, "READ_MEM") == 0) || (strcmp(cmd, "read_mem") == 0)){
		api_handle_read_mem(rest);
	}else if ((strcmp(cmd, "WAIT_MEM") == 0) || (strcmp(cmd, "wait_mem") == 0)){
		api_handle_wait_mem(rest);
	}else if ((strcmp(cmd, "READ_SYMBOL") == 0) || (strcmp(cmd, "read_symbol") == 0)){
		api_handle_read_symbol(rest);
	}else if ((strcmp(cmd, "WRITE_SYMBOL") == 0) || (strcmp(cmd, "write_symbol") == 0)){
		api_handle_write_symbol(rest);
	}else if ((strcmp(cmd, "SET_INPUT") == 0) || (strcmp(cmd, "set_input") == 0)){
		api_handle_set_input(rest);
	}else if ((strcmp(cmd, "QUEUE_INPUT") == 0) || (strcmp(cmd, "queue_input") == 0)){
		api_handle_queue_input(rest);
	}else if ((strcmp(cmd, "CLEAR_INPUT") == 0) || (strcmp(cmd, "clear_input") == 0)){
		api_handle_clear_input(rest);
	}else if ((strcmp(cmd, "RUN_FRAMES") == 0) || (strcmp(cmd, "run_frames") == 0)){
		api_handle_run_frames(rest);
	}else if ((strcmp(cmd, "LOAD_ROM") == 0) || (strcmp(cmd, "load_rom") == 0)){
		api_handle_load_rom(rest);
	}else if ((strcmp(cmd, "SCREENSHOT") == 0) || (strcmp(cmd, "screenshot") == 0)){
		api_handle_screenshot(rest);
	}else if ((strcmp(cmd, "PAUSE") == 0) || (strcmp(cmd, "pause") == 0)){
		api_state.run_frames_remaining = 0U;
		mainui_debug_set_paused(TRUE);
		api_reply_ok_simple(NULL);
	}else if ((strcmp(cmd, "RESUME") == 0) || (strcmp(cmd, "resume") == 0) || (strcmp(cmd, "RUN") == 0) || (strcmp(cmd, "run") == 0)){
		mainui_debug_set_paused(FALSE);
		api_reply_ok_simple(NULL);
	}else if ((strcmp(cmd, "STEP_FRAME") == 0) || (strcmp(cmd, "step_frame") == 0)){
		api_state.run_frames_remaining = 0U;
		mainui_debug_step_frame();
		api_reply_ok_simple(NULL);
	}else if ((strcmp(cmd, "RESET") == 0) || (strcmp(cmd, "reset") == 0)){
		api_state.run_frames_remaining = 0U;
		api_wait_clear();
		api_input_clear_all();
		mainui_reset_rom();
		api_reply_ok_simple(NULL);
	}else if ((strcmp(cmd, "QUIT") == 0) || (strcmp(cmd, "quit") == 0)){
		api_reply_ok_simple(NULL);
		mainui_request_quit();
	}else{
		api_reply_error("Unknown command");
	}
}

static void api_try_open_listener(void)
{
	api_socket_t s;
	struct sockaddr_in sa;
	int opt = 1;
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	WSADATA wsadata;
#endif
	uint32 now_ms = SDL_GetTicks();
	if (!api_state.enabled){ return; }
	if (api_state.listen_sock != API_INVALID_SOCKET){ return; }
	if (now_ms < api_state.retry_at_ms){ return; }
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	if (!api_state.wsa_started){
		if (WSAStartup(MAKEWORD(2,2), &wsadata) != 0){
			api_state.retry_at_ms = now_ms + API_RETRY_MS;
			return;
		}
		api_state.wsa_started = TRUE;
	}
#endif
	s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
	if (s == API_INVALID_SOCKET){
		api_state.retry_at_ms = now_ms + API_RETRY_MS;
		return;
	}
	setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char*)&opt, sizeof(opt));
	if (!api_socket_set_nonblock(s)){
		API_CLOSESOCK(s);
		api_state.retry_at_ms = now_ms + API_RETRY_MS;
		return;
	}
	memset(&sa, 0, sizeof(sa));
	sa.sin_family = AF_INET;
	sa.sin_port = htons((uint16)(api_state.port & 0xFFFFU));
	sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (bind(s, (struct sockaddr*)&sa, (socklen_t)sizeof(sa)) != 0){
		API_CLOSESOCK(s);
		api_state.retry_at_ms = now_ms + API_RETRY_MS;
		return;
	}
	if (listen(s, 1) != 0){
		API_CLOSESOCK(s);
		api_state.retry_at_ms = now_ms + API_RETRY_MS;
		return;
	}
	api_state.listen_sock = s;
	api_state.retry_at_ms = 0U;
	print_message("API: listening on 127.0.0.1:%u\n", (unsigned)api_state.port);
	mainui_system_message("API SERVER LISTENING: 127.0.0.1:%u", (unsigned)api_state.port);
}

static void api_accept_client(void)
{
	struct sockaddr_in peer;
	socklen_t plen = (socklen_t)sizeof(peer);
	api_socket_t cs;
	if ((api_state.listen_sock == API_INVALID_SOCKET) || (api_state.client_sock != API_INVALID_SOCKET)){ return; }
	cs = accept(api_state.listen_sock, (struct sockaddr*)&peer, &plen);
	if (cs == API_INVALID_SOCKET){ return; }
	if (!api_socket_set_nonblock(cs)){
		API_CLOSESOCK(cs);
		return;
	}
	api_state.client_sock = cs;
	api_state.rx_len = 0U;
	api_state.tx_len = 0U;
	api_state.tx_off = 0U;
	{
		char hello[128];
		snprintf(hello, sizeof(hello), "{\"ok\":1,\"hello\":\"CUzeBox API\",\"port\":%u}", (unsigned)api_state.port);
		api_queue_json(hello);
	}
	mainui_system_message("API CLIENT CONNECTED");
}

static void api_flush_tx(void)
{
	sint32 wr;
	if ((api_state.client_sock == API_INVALID_SOCKET) || (api_state.tx_len == api_state.tx_off)){ return; }
	wr = (sint32)send(api_state.client_sock,
		api_state.tx_buf + api_state.tx_off,
		(int)(api_state.tx_len - api_state.tx_off),
		0);
	if (wr <= 0){
		if (!api_would_block()){ api_close_client(); }
		return;
	}
	api_state.tx_off += (auint)wr;
	if (api_state.tx_off >= api_state.tx_len){
		api_state.tx_off = 0U;
		api_state.tx_len = 0U;
	}
}

static void api_consume_rx(void)
{
	char line[2048];
	auint i;
	auint start = 0U;
	auint budget = 8U;
	for (i = 0U; (i < api_state.rx_len) && (budget != 0U); ++i){
		if (api_state.rx_buf[i] == '\n'){
			auint len = i - start;
			if (len >= sizeof(line)){ len = sizeof(line) - 1U; }
			memcpy(line, api_state.rx_buf + start, len);
			line[len] = 0;
			api_trim(line);
			if (line[0] != 0){ api_process_command(line); }
			start = i + 1U;
			budget--;
		}
	}
	if (start != 0U){
		memmove(api_state.rx_buf, api_state.rx_buf + start, api_state.rx_len - start);
		api_state.rx_len -= start;
	}
}

static void api_recv_rx(void)
{
	sint32 rd;
	if (api_state.client_sock == API_INVALID_SOCKET){ return; }
	if (api_state.rx_len >= (API_RX_CAP - 1U)){
		api_close_client();
		return;
	}
	rd = (sint32)recv(api_state.client_sock, api_state.rx_buf + api_state.rx_len, (int)(API_RX_CAP - 1U - api_state.rx_len), 0);
	if (rd == 0){
		api_close_client();
		return;
	}
	if (rd < 0){
		if (!api_would_block()){ api_close_client(); }
		return;
	}
	api_state.rx_len += (auint)rd;
	api_state.rx_buf[api_state.rx_len] = 0;
	api_consume_rx();
}

void api_server_configure(boole enable, auint port)
{
	if (port == 0U){ port = API_SERVER_DEFAULT_PORT; }
	if ((!enable) && api_state.enabled){
		api_state.enabled = FALSE;
		api_state.run_frames_remaining = 0U;
		api_wait_clear();
		api_close_client();
		api_close_listener();
		api_input_clear_all();
		mainui_system_message("API SERVER DISABLED");
		return;
	}
	if ((api_state.enabled == enable) && (api_state.port == port)){ return; }
	api_state.enabled = enable ? TRUE : FALSE;
	api_state.port = port;
	api_state.run_frames_remaining = 0U;
	api_wait_clear();
	api_close_client();
	api_close_listener();
	if (api_state.enabled){
		api_try_open_listener();
	}
}

boole api_server_is_enabled(void)
{
	return api_state.enabled;
}

auint api_server_get_port(void)
{
	return api_state.port;
}

void api_server_tick(void)
{
	if (!api_state.enabled){ return; }
	api_try_open_listener();
	api_accept_client();
	api_flush_tx();
	api_recv_rx();
	api_flush_tx();
}

void api_server_frame_begin(void)
{
	auint i;
	if (!api_state.enabled){ return; }
	for (i = 0U; i < API_INPUT_PORTS; ++i){
		api_input_prime_slot(i);
		if (api_state.input[i].active && (api_state.input[i].frames_remaining != 0U)){
			cu_ctr_setsnes(i, api_state.input[i].buttons);
		}
	}
}

void api_server_frame_end(void)
{
	auint i;
	if (!api_state.enabled){ return; }
	for (i = 0U; i < API_INPUT_PORTS; ++i){
		if (api_state.input[i].active && (api_state.input[i].frames_remaining != 0U)){
			api_state.input[i].frames_remaining--;
			if (api_state.input[i].frames_remaining == 0U){
				api_state.input[i].active = FALSE;
				api_state.input[i].buttons = 0U;
				cu_ctr_setsnes(i, 0U);
			}
		}
	}
	api_wait_check_now();
	if (mainui_debug_is_paused()){
		api_state.run_frames_remaining = 0U;
		return;
	}
	if (api_state.run_frames_remaining != 0U){
		api_state.run_frames_remaining--;
		if (api_state.run_frames_remaining == 0U){
			mainui_debug_set_paused(TRUE);
		}
	}
}

void api_server_notify_rom_loaded(void)
{
	api_state.run_frames_remaining = 0U;
	api_wait_clear();
	api_input_clear_all();
}

void api_server_shutdown(void)
{
	api_state.enabled = FALSE;
	api_state.run_frames_remaining = 0U;
	api_wait_clear();
	api_close_client();
	api_close_listener();
	mainui_system_message("API SERVER DISABLED");
#if defined(WIN32) || defined(_WIN32) || defined(__CYGWIN__) || defined(__MINGW32__)
	if (api_state.wsa_started){
		WSACleanup();
		api_state.wsa_started = FALSE;
	}
#endif
}

#endif

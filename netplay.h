#ifndef NETPLAY_H
#define NETPLAY_H

#include "types.h"
#include "rollback.h"

#ifndef VER_NAME
#define VER_NAME "unknown"
#endif

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Which builds can play each other. Builds whose emulation core, netplay wire
 * format and features are the same (the key, see tools/netplay_compat.py) play
 * together whatever their release names. The version name sent to peers and
 * the lobby is "<release>+<8 hex digit key>"; older builds send the release
 * name alone and only match the same name.
 */
uint32	netplay_build_id(void);	/* the key */
char const*	netplay_version_name(void);
boole	netplay_versions_compatible(char const *a, char const *b);
/* The release part of a version name, for people. */
void	netplay_version_display(char const *v, char *out, auint size);

typedef enum{
	NETPLAY_MODE_NONE = 0,
	NETPLAY_MODE_CLIENT,
	NETPLAY_MODE_SERVER
} netplay_mode_t;

typedef enum{
	NETPLAY_ROM_SYNC_OFF = 0,
	NETPLAY_ROM_SYNC_MISSING = 1,
	NETPLAY_ROM_SYNC_MISMATCH = 2,
	NETPLAY_ROM_SYNC_ALWAYS = 3
} netplay_rom_sync_mode_t;

enum{
	NETPLAY_FEATURE_COMPAT   = 0x00000001UL,
	NETPLAY_FEATURE_IPV6     = 0x00000002UL,
	NETPLAY_FEATURE_ROM_SYNC = 0x00000004UL,
	NETPLAY_FEATURE_ROM_TCP  = 0x00000008UL,
	/* The host's game can be sent over the match connection itself (through
	 * the relay too), not only by a direct TCP connection. */
	NETPLAY_FEATURE_ROM_CONN = 0x00000010UL
};
#define NETPLAY_FEATURES_DEFAULT	(NETPLAY_FEATURE_COMPAT | NETPLAY_FEATURE_IPV6 | NETPLAY_FEATURE_ROM_SYNC | NETPLAY_FEATURE_ROM_TCP | NETPLAY_FEATURE_ROM_CONN)


#define NETPLAY_LOBBY_OWNER_HOST	0U
#define NETPLAY_LOBBY_OWNER_GUEST	1U
#define NETPLAY_LOBBY_OWNER_NONE	0xFFU
#define NETPLAY_LOBBY_CHAT_LINES	24U
#define NETPLAY_LOBBY_CHAT_LINE_CHARS	96U
#define NETPLAY_LOBBY_NAME_LEN	12U
#define NETPLAY_LOBBY_PAD_LABEL_LEN	12U
#define NETPLAY_RELAY_HOST_LEN	255U
#define NETPLAY_RELAY_ROOM_CODE_LEN	8U
#define NETPLAY_RELAY_GAME_TITLE_LEN	48U
#define NETPLAY_RELAY_BROWSE_MAX	8U
/* Emulator matchmaking lobby: a relay server listing matches by game and version. */
#define NETPLAY_LOBBY_SERVER_DEFAULT	"uzenet.us"
#define NETPLAY_LOBBY_PORT_DEFAULT	43810U
#define NETPLAY_LOBBY_LIST_MAX	8U
#define NETPLAY_EMU_VERSION_LEN	31U
#define NETPLAY_LOBBY_NOTE_LEN	31U
/* Lobby chat: one public channel on the lobby server. */
#define NETPLAY_CHAT_NAME_LEN	15U
#define NETPLAY_CHAT_TEXT_LEN	119U
#define NETPLAY_CHAT_PAGE	8U
#define NETPLAY_IFACE_MAX		32U
#define NETPLAY_IFACE_VALUE_LEN	64U
#define NETPLAY_IFACE_LABEL_LEN	128U
#define NETPLAY_ADDR_STR_LEN	64U
#define NETPLAY_SCOPE_STR_LEN	24U

typedef struct{
	char	room_code[NETPLAY_RELAY_ROOM_CODE_LEN + 1U];
	char	host_name[NETPLAY_LOBBY_NAME_LEN + 1U];
	char	game_title[NETPLAY_RELAY_GAME_TITLE_LEN + 1U];
	auint	member_count;
	boole	is_public;
	/* Lobby matches only: */
	uint32	rom_crc;
	char	emu_version[NETPLAY_EMU_VERSION_LEN + 1U];
	auint	age_s;
	boole	in_progress;
	boole	watchable;	/* its host streams it: spectators can watch */
	auint	watchers;	/* how many watch it now (0 from relays that don't say) */
	char	note[NETPLAY_LOBBY_NOTE_LEN + 1U];
} netplay_relay_room_entry_t;

typedef struct{
	uint32	id;
	auint	age_s;
	char	name[NETPLAY_CHAT_NAME_LEN + 1U];
	char	text[NETPLAY_CHAT_TEXT_LEN + 1U];
	boole	match;		/* the server's "is hosting ... - room CODE" line */
	char	room_code[NETPLAY_RELAY_ROOM_CODE_LEN + 1U];
	boole	wanted;		/* the server's "wants to play <title>" line */
} netplay_chat_msg_t;

typedef struct{
	char	value[NETPLAY_IFACE_VALUE_LEN];
	char	label[NETPLAY_IFACE_LABEL_LEN];
} netplay_interface_entry_t;

typedef struct{
	boole	active;
	boole	is_host;
	boole	asset_local_ready;
	boole	asset_peer_ready;
	boole	local_ready;
	boole	peer_ready;
	boole	seat_map_valid;
	boole	can_start;
	auint	max_players;
	auint	ping_ms;
	auint	ping_smoothed_ms;
	auint	ping_jitter_ms;
	uint8	seat_owner_peer[ROLLBACK_MAX_PLAYERS];
	uint8	seat_pad_index[ROLLBACK_MAX_PLAYERS];
	boole	pending_request_valid[ROLLBACK_MAX_PLAYERS];
	uint8	pending_request_owner_peer[ROLLBACK_MAX_PLAYERS];
	uint8	pending_request_pad_index[ROLLBACK_MAX_PLAYERS];
	char	local_name[NETPLAY_LOBBY_NAME_LEN + 1U];
	char	peer_name[NETPLAY_LOBBY_NAME_LEN + 1U];
	char	local_pad_labels[ROLLBACK_MAX_PLAYERS][NETPLAY_LOBBY_PAD_LABEL_LEN + 1U];
	char	peer_pad_labels[ROLLBACK_MAX_PLAYERS][NETPLAY_LOBBY_PAD_LABEL_LEN + 1U];
} netplay_lobby_status_t;

typedef struct{
	boole	initialized;
	boole	relay_mode;
	boole	relay_room_ready;
	boole	relay_peer_present;
	boole	relay_direct_established;
	boole	enabled;
	boole	connected;
	boole	hello_sent;
	boole	hello_acked;
	boole	query_discovery;
	boole	compat_ok;
	boole	caps_sent;
	boole	peer_caps;
	boole	local_ready;
	boole	peer_ready;
	boole	session_started;
	boole	rom_present;
	boole	rom_sendable;
	boole	rom_transfer_needed;
	netplay_mode_t	mode;
	netplay_rom_sync_mode_t	rom_sync_mode;
	uint32	local_session;
	uint32	peer_session;
	uint32	tx_seq;
	uint32	rx_last_seq;
	boole	rx_seq_init;
	uint32	rx_dup_count;
	uint32	rx_ooo_count;
	uint32	rx_gap_count;
	auint	local_port;
	auint	peer_port;
	boole	socket_ipv6;
	boole	peer_addr_ipv6;
	boole	relay_addr_ipv6;
	auint	local_player;
	auint	peer_player;
	uint32	local_player_mask;
	uint32	peer_player_mask;
	auint	max_players;
	boole	lobby_active;
	boole	lobby_is_host;
	boole	lobby_local_ready;
	boole	lobby_peer_ready;
	boole	lobby_seat_map_valid;
	auint	ping_ms;
	auint	ping_smoothed_ms;
	auint	ping_jitter_ms;
	uint8	lobby_seat_owner_peer[ROLLBACK_MAX_PLAYERS];
	uint8	lobby_seat_pad_index[ROLLBACK_MAX_PLAYERS];
	uint32	rom_crc;
	uint32	peer_rom_crc;
	uint32	rom_size;
	uint32	peer_rom_size;
	uint32	build_id;
	uint32	peer_build_id;
	uint32	feature_flags;
	uint32	peer_feature_flags;
	auint	rom_tcp_port;
	auint	peer_rom_tcp_port;
	char	rom_name[64];
	char	peer_rom_name[64];
	char	peer_host[256];
	auint	relay_server_port;
	char	relay_server_host[NETPLAY_RELAY_HOST_LEN + 1U];
	char	relay_room_code[NETPLAY_RELAY_ROOM_CODE_LEN + 1U];
	char	network_interface[NETPLAY_IFACE_VALUE_LEN];
	char	network_interface_label[NETPLAY_IFACE_LABEL_LEN];
	char	local_ipv4[NETPLAY_ADDR_STR_LEN];
	char	local_ipv6[NETPLAY_ADDR_STR_LEN];
	char	local_ipv4_scope[NETPLAY_SCOPE_STR_LEN];
	char	local_ipv6_scope[NETPLAY_SCOPE_STR_LEN];
	char	active_local_addr[NETPLAY_ADDR_STR_LEN];
	char	active_local_scope[NETPLAY_SCOPE_STR_LEN];
	char	notice[128];
	char	local_name[NETPLAY_LOBBY_NAME_LEN + 1U];
	char	peer_name[NETPLAY_LOBBY_NAME_LEN + 1U];
	char	local_pad_labels[ROLLBACK_MAX_PLAYERS][NETPLAY_LOBBY_PAD_LABEL_LEN + 1U];
	char	peer_pad_labels[ROLLBACK_MAX_PLAYERS][NETPLAY_LOBBY_PAD_LABEL_LEN + 1U];
	char	compat_reason[128];
} netplay_status_t;

typedef struct{
	auint	local_player;
	uint32	local_player_mask;
	auint	max_players;
	uint32	feature_flags;
	uint32	build_id;
	boole	rom_send_enabled;
	boole	rom_receive_enabled;
	netplay_rom_sync_mode_t	rom_sync_mode;
	auint	rom_tcp_port;
	uint32	rom_max_size;
	auint	relay_server_port;
	boole	relay_allow_direct;
	boole	relay_allow_relay;
	char	relay_server_host[NETPLAY_RELAY_HOST_LEN + 1U];
	char	network_interface[NETPLAY_IFACE_VALUE_LEN];
	char	local_name[NETPLAY_LOBBY_NAME_LEN + 1U];
	char	local_pad_labels[ROLLBACK_MAX_PLAYERS][NETPLAY_LOBBY_PAD_LABEL_LEN + 1U];
	/* Preferred lobby server, "host" or "host:port" ("[v6addr]:port"). */
	char	lobby_server[NETPLAY_RELAY_HOST_LEN + 1U];
} netplay_config_t;

void	netplay_init(void);
void	netplay_shutdown(void);
void	netplay_reset(void);

void	netplay_set_local_identity(uint32 rom_crc, uint32 build_id, uint32 feature_flags, auint local_player, auint max_players);
void	netplay_get_local_identity(uint32 *rom_crc, uint32 *build_id, uint32 *feature_flags, auint *local_player, auint *max_players);
void	netplay_get_config(netplay_config_t *cfg);
void	netplay_set_config(netplay_config_t const *cfg);
void	netplay_set_rom_sync_mode(netplay_rom_sync_mode_t mode);
netplay_rom_sync_mode_t netplay_get_rom_sync_mode(void);

boole	netplay_open_client(char const *host, auint port, auint local_port);
boole	netplay_open_server(auint local_port);
boole	netplay_open_relay_host(char const *relay_host, auint relay_port, auint local_port, char const *room_code, boole public_room, char const *game_title);
boole	netplay_open_relay_join(char const *relay_host, auint relay_port, char const *room_code, auint local_port);
/* TRUE: later relay joins accept the host's game whatever is loaded here (the
** host sends its copy when this side lacks it); FALSE: only the same game. */
void	netplay_join_any_game(boole on);
boole	netplay_relay_fetch_public_rooms(char const *relay_host, auint relay_port, netplay_relay_room_entry_t *entries, auint max_entries, auint *out_count, char *status, auint status_size);
/* Splits "host", "host:port", "[v6]:port" or a bare IPv6 address. */
boole	netplay_parse_server(char const *spec, auint default_port, char *host, auint host_size, auint *port);
/* Emulator lobby: matches for this version (and rom_crc unless 0), oldest first. */
boole	netplay_lobby_fetch_matches(char const *lobby_server, uint32 rom_crc, netplay_relay_room_entry_t *entries, auint max_entries, auint *out_count, auint *out_total, char *status, auint status_size);
/* The same for matches being played that can be watched (their hosts stream them). */
boole	netplay_lobby_fetch_watchable(char const *lobby_server, uint32 rom_crc, netplay_relay_room_entry_t *entries, auint max_entries, auint *out_count, auint *out_total, char *status, auint status_size);
/*
** Spectating. The host of a public lobby match streams it (its match replay
** bytes) through the lobby server: netplay_stream_begin() when the match
** starts (TRUE when this match streams), _add() for each piece, _end() when
** it stops. Pieces lost on the way are sent again.
*/
boole	netplay_stream_begin(boole allowed);
void	netplay_stream_add(void const *data, auint size);
void	netplay_stream_end(void);
/* Spectators of this match in the last 10 s, as the lobby server last said. */
auint	netplay_stream_spectators(void);
/* A spectator reads a match's stream from the lobby server: _begin, then
** _poll each frame, which copies what has arrived to out (up to out_size)
** and returns 1 (out_len bytes, maybe 0), 2 (a new match started in the room:
** what came before is void, out holds the start of the new one), or -1 (see
** status). *live turns FALSE once the host has left and everything it sent
** has come: no more is coming. */
boole	netplay_spectate_begin(char const *lobby_server, char const *room_code, char *status, auint status_size);
int	netplay_spectate_poll(uint8 *out, auint out_size, auint *out_len, boole *live, char *status, auint status_size);
void	netplay_spectate_end(void);
/* Rankings. The host reports a match result (1 = player 1 won, 2 = player 2,
** 3 = draw) at the frame it came; the lobby counts it once. */
boole	netplay_report_result(auint result, auint frame, char const *p1, char const *p2);
typedef struct{
	char	name[NETPLAY_LOBBY_NAME_LEN + 1U];
	auint	played;
	auint	wins;
	auint	losses;
	auint	draws;
}netplay_ranking_t;
#define NETPLAY_RANKINGS_PAGE 8U
/* The leaderboard of rom_crc's game, or of all games for 0. */
boole	netplay_rankings_fetch(char const *lobby_server, uint32 rom_crc, auint offset, netplay_ranking_t *entries, auint max_entries, auint *out_count, auint *out_total, char *status, auint status_size);
/* Lobby chat: posts text (when not NULL or empty) under the netplay name, then
** returns the messages after after_id (0: the newest), oldest first, and the
** newest id. Ask again from the last id while it is below *out_latest. */
boole	netplay_lobby_chat(char const *lobby_server, uint32 after_id, char const *text, netplay_chat_msg_t *msgs, auint max_msgs, auint *out_count, uint32 *out_latest, char *status, auint status_size);
/* The same without waiting: _begin sends the request (1 sent, 0 one is
** still out, -1 failed: see status); _check, called on later frames, gives 1
** with the answer, 0 while none has come, -1 on an error or after 3 s. */
int	netplay_lobby_chat_begin(char const *lobby_server, uint32 after_id, char const *text, char *status, auint status_size);
int	netplay_lobby_chat_check(netplay_chat_msg_t *msgs, auint max_msgs, auint *out_count, uint32 *out_latest, char *status, auint status_size);
/* Makes the next post (by either call above) a request for a game: its text
** is the game's title and the server posts "wants to play <title>", at most
** once a minute per player. */
void	netplay_lobby_chat_next_is_ask(void);
/* Hosts the loaded game as a lobby match (public) or a code-only room on the lobby server. */
boole	netplay_lobby_host_match(char const *lobby_server, auint local_port, boole public_room, char const *game_title);
boole	netplay_lobby_join_match(char const *lobby_server, char const *room_code, auint local_port);
/* Short note shown with the next match this emulator hosts ("best of 3"). */
void	netplay_set_lobby_note(char const *note);
char const*	netplay_get_lobby_note(void);
/* The lobby page link that opens room_code: https://<lobby host>/emu_lobby/?code=CODE */
boole	netplay_lobby_invite_link(char const *lobby_server, char const *room_code, char *out, auint out_size);
auint	netplay_refresh_interfaces(void);
auint	netplay_get_interface_count(void);
char const*	netplay_get_interface_label(auint idx);
char const*	netplay_get_interface_value(auint idx);
auint	netplay_find_interface_value(char const *value);
void	netplay_disconnect(void);
void	netplay_poll(void);

boole	netplay_send_input(auint frame, auint player, auint buttons);
boole	netplay_send_state_hash(auint frame, uint32 hash);
/* Desync repair: the guest asks the host for its machine state. */
void	netplay_repair_request(void);
/* The guest applied the host's state (ok) or gave up; frame is its current one. */
void	netplay_repair_finished(boole ok, auint frame);
/* While waiting for the peer: repeats older inputs it may have missed. */
void	netplay_resend_inputs(void);
/* Once for each frame: milliseconds to slow down by to stay with the peer. */
auint	netplay_pace(auint frame);
boole	netplay_send_device_event(auint frame, rollback_device_event_t const *ev);
boole	netplay_is_connected(void);
/* During a match: how long the peer has been silent, once it is long enough
** to show (0 otherwise), and its name. The match waits netplay_rejoin_wait_ms()
** for it to come back (a dropped connection, a new network) before ending. */
auint	netplay_peer_quiet_ms(char *name, auint name_size);
auint	netplay_rejoin_wait_ms(void);
void	netplay_get_status(netplay_status_t *status);

void	netplay_lobby_get_status(netplay_lobby_status_t *status);
boole	netplay_lobby_set_seat(auint seat, auint owner_peer, auint pad_index);
boole	netplay_lobby_request_seat(auint seat, auint owner_peer, auint pad_index);
boole	netplay_lobby_approve_request(auint seat, boole approve);
void	netplay_lobby_set_ready(boole ready);
boole	netplay_lobby_start_match(void);
boole	netplay_lobby_send_chat(char const *text);
auint	netplay_lobby_get_chat_count(void);
boole	netplay_lobby_get_chat_line(auint index, char *dst, auint dst_size);

#ifdef __cplusplus
}
#endif

#endif

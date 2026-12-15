#ifndef UZENET_RELAY_PROTOCOL_H
#define UZENET_RELAY_PROTOCOL_H

#include <stdint.h>

#define UZRL_MAGIC_U32 0x555A524CUL
#define UZRL_VERSION 1
#define UZRL_ROOM_CODE_LEN 8
#define UZRL_NAME_LEN 16
#define UZRL_MAX_RELAY_PAYLOAD 1200
#define UZRL_ADDRLEN_MAX 16
#define UZRL_GAME_TITLE_LEN 48
#define UZRL_ROOM_LIST_MAX 8
#define UZRL_EMU_VERSION_LEN 32
#define UZRL_LOBBY_NOTE_LEN 32
#define UZRL_LOBBY_LIST_MAX 8
#define UZRL_CHAT_TEXT_LEN 120
#define UZRL_CHAT_LIST_MAX 8

#pragma pack(push, 1)
typedef struct {
	uint32_t magic_be;
	uint8_t version;
	uint8_t type;
	uint8_t flags;
	uint8_t header_len;
	uint32_t session_id_be;
	uint32_t room_id_be;
	uint32_t seq_be;
	uint16_t payload_len_be;
	uint16_t reserved_be;
} uzrl_header_t;
#pragma pack(pop)

enum {
	UZRL_FLAG_ALLOW_DIRECT = 0x01,
	UZRL_FLAG_ALLOW_RELAY  = 0x02,
	UZRL_FLAG_ROOM_OWNER   = 0x04,
	UZRL_FLAG_PEER_IPV6    = 0x08,
	UZRL_FLAG_PUBLIC_ROOM  = 0x10,
	/* Room is an emulator matchmaking lobby match (see LOBBY_LIST_REQ). */
	UZRL_FLAG_EMU_LOBBY    = 0x20,
	/* Lobby list entry: a guest has joined and the match is being played. */
	UZRL_FLAG_IN_PROGRESS  = 0x40,
	/* Lobby list entry: the host streams the match; it can be watched. */
	UZRL_FLAG_SPECTATE     = 0x80
};

/* uzrl_lobby_list_req_t.flags */
enum {
	UZRL_LOBBY_LIST_INCLUDE_FULL = 0x01,
	/* Only matches being played that can be watched. */
	UZRL_LOBBY_LIST_WATCHABLE    = 0x02,
	/* After the entries, one byte per entry: how many are watching it (0..255).
	 * Relays from before this flag ignore it and send the entries only, so a
	 * client reads the bytes only when the payload is long enough for them. */
	UZRL_LOBBY_LIST_WATCHERS     = 0x04
};

enum {
	UZRLT_CREATE_REQ        = 0x10,
	UZRLT_JOIN_REQ          = 0x11,
	UZRLT_HEARTBEAT         = 0x12,
	UZRLT_LEAVE             = 0x13,
	UZRLT_PUNCH_OK          = 0x14,
	UZRLT_LIST_REQ          = 0x15,
	UZRLT_LOBBY_LIST_REQ    = 0x16,
	UZRLT_LOBBY_CHAT_REQ    = 0x17,
	/* From a WebSocket gateway only: the browser behind this UDP port. */
	UZRLT_GATEWAY_CLIENT    = 0x18,
	/* Chat moderation, with the relay's admin token. */
	UZRLT_CHAT_ADMIN_REQ    = 0x19,
	/* Spectating: the host's match stream, and spectators asking for it. */
	UZRLT_STREAM_DATA       = 0x1A,
	UZRLT_SPECTATE_REQ      = 0x1B,
	/* Rankings: the host's report of a match result, and the leaderboard. */
	UZRLT_RANKINGS_REQ      = 0x1C,
	UZRLT_RESULT_REPORT     = 0x1D,
	UZRLT_RELAY_DATA        = 0x20,
	UZRLT_ROOM_CREATED      = 0x30,
	UZRLT_ROOM_JOINED       = 0x31,
	UZRLT_PEER_INFO         = 0x32,
	UZRLT_PEER_LEFT         = 0x33,
	UZRLT_PUNCH_STATUS      = 0x34,
	UZRLT_RELAY_FROM_PEER   = 0x35,
	UZRLT_HEARTBEAT_ACK     = 0x36,
	UZRLT_ROOM_LIST         = 0x37,
	UZRLT_LOBBY_LIST        = 0x38,
	UZRLT_LOBBY_CHAT        = 0x39,
	UZRLT_CHAT_ADMIN        = 0x3A,
	UZRLT_STREAM_ACK        = 0x3B,
	UZRLT_SPECTATE_DATA     = 0x3C,
	UZRLT_RANKINGS          = 0x3D,
	UZRLT_ERROR             = 0x3F
};

enum {
	UZRL_ERR_NONE               = 0,
	UZRL_ERR_BAD_PACKET         = 1,
	UZRL_ERR_UNSUPPORTED        = 2,
	UZRL_ERR_ROOM_EXISTS        = 3,
	UZRL_ERR_ROOM_NOT_FOUND     = 4,
	UZRL_ERR_ROOM_FULL          = 5,
	UZRL_ERR_APP_MISMATCH       = 6,
	UZRL_ERR_NO_ROOM            = 7,
	UZRL_ERR_NO_PEER            = 8,
	UZRL_ERR_INTERNAL           = 9,
	UZRL_ERR_VERSION_MISMATCH   = 10,
	/* This address already hosts the most rooms the relay allows. */
	UZRL_ERR_TOO_MANY_ROOMS     = 11,
	/* Lobby chat: too many messages from this address; try again shortly. */
	UZRL_ERR_CHAT_LIMIT         = 12,
	/* Lobby chat is turned off on this relay. */
	UZRL_ERR_CHAT_OFF           = 13,
	/* Lobby chat: the message was refused (a blocked word, or the sender is
	 * blocked for a while). */
	UZRL_ERR_CHAT_REFUSED       = 14,
	/* Lobby chat: another player in the lobby is using this name. */
	UZRL_ERR_NAME_TAKEN         = 15,
	/* Spectating: the match does not stream (yet), or its stream is too long. */
	UZRL_ERR_NO_STREAM          = 16
};

enum {
	UZRL_AF_UNSPEC = 0,
	UZRL_AF_IPV4   = 4,
	UZRL_AF_IPV6   = 6
};

#pragma pack(push, 1)
typedef struct {
	char room_code[UZRL_ROOM_CODE_LEN];
	uint32_t app_id_be;
	char name[UZRL_NAME_LEN];
	uint8_t want_direct;
	uint8_t want_relay;
	uint8_t reserved[2];
} uzrl_room_req_t;
#pragma pack(pop)

#pragma pack(push, 1)
typedef struct {
	uzrl_room_req_t base;
	uint8_t room_flags;
	uint8_t reserved2[3];
	char game_title[UZRL_GAME_TITLE_LEN];
} uzrl_room_req_v2_t;
#pragma pack(pop)

/*
 * v3 adds the emulator version name (for CUzeboxEX, its VER_NAME such as
 * "v2026.12.09.2"). Netplay only works between compatible versions, so the
 * relay refuses a JOIN whose version isn't compatible with the host's, and the
 * lobby list can be filtered by it. A version ending in "+" and 8 hex digits
 * carries a compatibility key: two such versions are compatible when the keys
 * are equal, whatever comes before them; other versions must be identical. Sent with CREATE_REQ and JOIN_REQ; older relays
 * read only the prefix they know. Setting UZRL_FLAG_EMU_LOBBY in room_flags
 * lists the room in the emulator lobby.
 */
#pragma pack(push, 1)
typedef struct {
	uzrl_room_req_v2_t v2;
	char emu_version[UZRL_EMU_VERSION_LEN];
} uzrl_room_req_v3_t;
#pragma pack(pop)

/* v4 adds the host's short lobby note ("best of 3", "beginners welcome"). */
#pragma pack(push, 1)
typedef struct {
	uzrl_room_req_v3_t v3;
	char note[UZRL_LOBBY_NOTE_LEN];
} uzrl_room_req_v4_t;
#pragma pack(pop)

/* LOBBY_LIST_REQ: app_id 0 and an empty version match anything. */
#pragma pack(push, 1)
typedef struct {
	uint32_t app_id_be;
	uint16_t offset_be;
	uint8_t limit;
	uint8_t flags;
	char emu_version[UZRL_EMU_VERSION_LEN];
} uzrl_lobby_list_req_t;
#pragma pack(pop)

#pragma pack(push, 1)
typedef struct {
	char room_code[UZRL_ROOM_CODE_LEN];
	char host_name[UZRL_NAME_LEN];
	char game_title[UZRL_GAME_TITLE_LEN];
	uint32_t app_id_be;
	char emu_version[UZRL_EMU_VERSION_LEN];
	uint16_t age_s_be;
	uint8_t member_count;
	uint8_t flags;
	char note[UZRL_LOBBY_NOTE_LEN];
} uzrl_lobby_entry_t;
#pragma pack(pop)

/* LOBBY_LIST: total = matching rooms; entries cover [offset, offset + count). */
#pragma pack(push, 1)
typedef struct {
	uint16_t total_be;
	uint16_t offset_be;
	uint8_t count;
	uint8_t reserved[3];
	uzrl_lobby_entry_t entries[UZRL_LOBBY_LIST_MAX];
} uzrl_lobby_list_resp_t;
#pragma pack(pop)

/*
 * Lobby chat: one public channel per relay, for everyone in the emulator
 * lobby. LOBBY_CHAT_REQ fetches the messages after after_id and, when text
 * is not empty, first posts text under name. The relay answers LOBBY_CHAT,
 * or ERROR CHAT_LIMIT / CHAT_OFF for a post it refuses. after_id 0 (or one
 * from before a relay restart) fetches the newest messages; otherwise the
 * oldest after after_id come first, so a client asks again while
 * latest_id is past the last entry it got. Messages are kept in memory
 * for an hour at most.
 *
 * The relay also posts a line itself when a public emulator lobby match
 * opens, flagged UZRL_CHAT_FLAG_MATCH: name is the host's name and text reads
 * "is hosting <title>[ - <note>] - room <CODE>", the room code always last,
 * so a client can offer to join it.
 *
 * A request with flags UZRL_CHAT_FLAG_WANTED asks for a game instead: text is
 * the game's title and the relay posts "wants to play <title>" under name,
 * flagged UZRL_CHAT_FLAG_WANTED, so players who have that game can host it.
 * (Requests without the flags byte, 140 bytes, are ordinary messages.)
 *
 * Names: a post under a name that another player (another address) used in
 * the lobby in the last hour, in the chat or as a match host, gets ERROR
 * NAME_TAKEN. "Player" may be used by anyone.
 */
#define UZRL_CHAT_FLAG_MATCH 0x01
#define UZRL_CHAT_FLAG_WANTED 0x02

#pragma pack(push, 1)
typedef struct {
	uint32_t after_id_be;
	char name[UZRL_NAME_LEN];
	char text[UZRL_CHAT_TEXT_LEN];
	uint8_t flags;          /* 0, or UZRL_CHAT_FLAG_WANTED */
	uint8_t reserved[3];
} uzrl_lobby_chat_req_t;
#pragma pack(pop)

/*
 * GATEWAY_CLIENT: a WebSocket gateway (an address given with --gateway) sends
 * this first from each browser's UDP socket, with the browser's own address,
 * so that chat limits, names and blocks apply per player, not per gateway.
 * Ignored from anywhere else; no reply.
 */
#pragma pack(push, 1)
typedef struct {
	char ip[48];
} uzrl_gateway_client_t;
#pragma pack(pop)

/*
 * CHAT_ADMIN_REQ: moderation, only with the token from the relay's
 * --admin-token-file (uzenet-relay-admin.py sends these). The relay answers
 * CHAT_ADMIN with a text report, or ERROR CHAT_REFUSED for a wrong token.
 *   LIST   the newest messages with their senders' addresses
 *   HIDE   stop serving message id
 *   BLOCK  refuse posts from the sender of message id for minutes, and hide
 *          that sender's messages
 *   UNBLOCK lift every block
 */
enum {
	UZRL_CHAT_ADMIN_LIST    = 1,
	UZRL_CHAT_ADMIN_HIDE    = 2,
	UZRL_CHAT_ADMIN_BLOCK   = 3,
	UZRL_CHAT_ADMIN_UNBLOCK = 4
};

#pragma pack(push, 1)
typedef struct {
	char token[64];
	uint8_t op;
	uint8_t reserved[3];
	uint32_t id_be;
	uint32_t minutes_be;
} uzrl_chat_admin_req_t;
#pragma pack(pop)

#pragma pack(push, 1)
typedef struct {
	uint32_t id_be;
	uint16_t age_s_be;
	uint8_t flags;          /* UZRL_CHAT_FLAG_* */
	uint8_t reserved;
	char name[UZRL_NAME_LEN];
	char text[UZRL_CHAT_TEXT_LEN];
} uzrl_chat_entry_t;
#pragma pack(pop)

#pragma pack(push, 1)
typedef struct {
	uint32_t latest_id_be;
	uint8_t count;
	uint8_t reserved[3];
	uzrl_chat_entry_t entries[UZRL_CHAT_LIST_MAX];
} uzrl_lobby_chat_resp_t;
#pragma pack(pop)

#pragma pack(push, 1)
typedef struct {
	char room_code[UZRL_ROOM_CODE_LEN];
	uint32_t app_id_be;
	uint8_t seat_index;
	uint8_t member_count;
	uint8_t direct_allowed;
	uint8_t relay_allowed;
	uint32_t assigned_session_id_be;
} uzrl_room_resp_t;
#pragma pack(pop)

/*
 * Dropped connections. A client's session id (assigned_session_id_be) is its
 * seat: the relay takes packets carrying it from any address as that client's.
 * In a match being played (both seats taken) it keeps a silent player's seat
 * for 35 s, not 15, and when a seated player's packets come from a new
 * address, it sends PEER_INFO again to both players with the new endpoints.
 *
 * The first fields are kept compatible with the original IPv4-only layout.
 * For IPv4 peers, peer_ipv4_be / peer_port_be remain valid legacy fields.
 * For IPv6 peers, peer_ipv4_be is zero, peer_port_be remains valid, and the
 * addr_family / peer_addr fields carry the real endpoint.
 */
#pragma pack(push, 1)
typedef struct {
	uint32_t app_id_be;
	uint8_t limit;
	uint8_t reserved[3];
} uzrl_room_list_req_t;
#pragma pack(pop)

#pragma pack(push, 1)
typedef struct {
	char room_code[UZRL_ROOM_CODE_LEN];
	char host_name[UZRL_NAME_LEN];
	char game_title[UZRL_GAME_TITLE_LEN];
	uint8_t member_count;
	uint8_t flags;
	uint8_t reserved[2];
} uzrl_room_list_entry_t;
#pragma pack(pop)

#pragma pack(push, 1)
typedef struct {
	uint8_t count;
	uint8_t reserved[3];
	uzrl_room_list_entry_t entries[UZRL_ROOM_LIST_MAX];
} uzrl_room_list_resp_t;
#pragma pack(pop)

#pragma pack(push, 1)
typedef struct {
	uint32_t peer_session_id_be;
	uint32_t peer_ipv4_be;
	uint16_t peer_port_be;
	uint8_t peer_seat_index;
	uint8_t flags;
	char peer_name[UZRL_NAME_LEN];
	uint8_t addr_family;
	uint8_t addr_len;
	uint8_t reserved[2];
	uint8_t peer_addr[UZRL_ADDRLEN_MAX];
} uzrl_peer_info_t;
#pragma pack(pop)

#pragma pack(push, 1)
typedef struct {
	uint8_t peer_ready;
	uint8_t direct_established;
	uint8_t relay_allowed;
	uint8_t reserved;
} uzrl_punch_status_t;
#pragma pack(pop)

#pragma pack(push, 1)
/* HEARTBEAT_ACK. watchers_be (added later; older relays send the first 8
 * bytes only): how many are watching the room's match stream right now, so
 * both players can show it. */
typedef struct {
	uint32_t echo_tag_be;
	uint32_t server_time_ms_be;
	uint16_t watchers_be;
	uint8_t reserved[2];
} uzrl_heartbeat_ack_t;
#pragma pack(pop)

#pragma pack(push, 1)
typedef struct {
	uint16_t code_be;
	char message[48];
} uzrl_error_t;
#pragma pack(pop)

/*
 * Spectating. The host of a match sends the relay its match stream (the
 * emulator's match replay records) with STREAM_DATA; the relay keeps it with
 * the room and answers STREAM_ACK with how much it has. Spectators ask for it
 * a piece at a time with SPECTATE_REQ and get SPECTATE_DATA.
 */
#define UZRL_STREAM_CHUNK 1024
/* uzrl_stream_data_t.flags: a new stream (a new match) starts here. */
#define UZRL_STREAM_FLAG_START 0x01
/* uzrl_spectate_data_t.flags: the host is still in the room. */
#define UZRL_SPECTATE_FLAG_LIVE 0x01

#pragma pack(push, 1)
typedef struct {
	uint32_t stream_id_be;
	uint32_t offset_be;	/* where data goes in the stream */
	uint8_t flags;
	uint8_t reserved[3];
	uint8_t data[UZRL_STREAM_CHUNK];	/* payload_len - 12 bytes of it */
} uzrl_stream_data_t;
#pragma pack(pop)

#pragma pack(push, 1)
typedef struct {
	uint32_t stream_id_be;
	uint32_t length_be;	/* bytes the relay has */
	uint16_t spectators_be;	/* spectators in the last 10 seconds */
	uint8_t reserved[2];
} uzrl_stream_ack_t;
#pragma pack(pop)

#pragma pack(push, 1)
typedef struct {
	char room_code[UZRL_ROOM_CODE_LEN];
	uint32_t stream_id_be;	/* 0 for the current stream */
	uint32_t offset_be;
	/* Padding follows: a reply carries at most as much data as the request's
	 * payload_len - 16, so the relay never sends more than it is sent. */
} uzrl_spectate_req_t;
#pragma pack(pop)

#pragma pack(push, 1)
typedef struct {
	uint32_t stream_id_be;
	uint32_t offset_be;
	uint32_t length_be;	/* the stream's length so far */
	uint8_t flags;
	uint8_t reserved[3];
	uint8_t data[UZRL_STREAM_CHUNK];	/* payload_len - 16 bytes of it */
} uzrl_spectate_data_t;
#pragma pack(pop)

/*
 * Rankings. Games tell the emulator who won (the 0x87 hex hint); the host of
 * a lobby match reports it with RESULT_REPORT. The relay also counts matches
 * played: a guest in a lobby match for a minute or more. RANKINGS_REQ asks
 * for the leaderboard of one game, or of all games together.
 */
#define UZRL_RANKINGS_MAX 8
#define UZRL_RESULT_P1   1
#define UZRL_RESULT_P2   2
#define UZRL_RESULT_DRAW 3

#pragma pack(push, 1)
typedef struct {
	uint8_t result;		/* UZRL_RESULT_* */
	uint8_t reserved[3];
	uint32_t frame_be;	/* the match frame it came at: repeats are counted once */
	char p1[UZRL_NAME_LEN];	/* player 1's and player 2's names */
	char p2[UZRL_NAME_LEN];
} uzrl_result_report_t;
#pragma pack(pop)

#pragma pack(push, 1)
typedef struct {
	uint32_t app_id_be;	/* ROM CRC, or 0 for all games */
	uint16_t offset_be;
	uint8_t limit;		/* at most UZRL_RANKINGS_MAX; 0 = that */
	uint8_t reserved;
} uzrl_rankings_req_t;
#pragma pack(pop)

#pragma pack(push, 1)
typedef struct {
	char name[UZRL_NAME_LEN];
	uint32_t played_be;
	uint32_t wins_be;
	uint32_t losses_be;
	uint32_t draws_be;
} uzrl_ranking_entry_t;
#pragma pack(pop)

#pragma pack(push, 1)
typedef struct {
	uint16_t total_be;	/* players ranked */
	uint16_t offset_be;
	uint8_t count;
	uint8_t reserved[3];
	uzrl_ranking_entry_t entries[UZRL_RANKINGS_MAX];	/* only count are sent */
} uzrl_rankings_resp_t;
#pragma pack(pop)

#endif

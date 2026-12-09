#ifndef NETPLAY_HOST_H
#define NETPLAY_HOST_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

boole main_get_loaded_rom_info(uint32 *crc32, uint32 *size, char *name, auint name_cap, boole *sendable);
boole main_get_loaded_rom_image(uint8 **data_out, uint32 *size_out, uint32 *crc32_out, char *name, auint name_cap);
boole main_load_rom_from_memory(uint8 const *data, uint32 size, char const *name);

/* Machine state that peers must share before frame 0: the host fills it in,
** both sides load it, and the synchronized reset applies it. Loading returns
** NULL, or why this side cannot play with that state. */
#define NETPLAY_START_STATE_SIZE 4224U
/* The guest's reply: which of the host's SD card files it has too. */
#define NETPLAY_START_REPLY_SIZE 32U
void main_netplay_start_state_save(uint8 *dst);
char const* main_netplay_start_state_load(uint8 const *src, boole is_host, uint8 *reply);
void main_netplay_start_state_reply(uint8 const *reply);
/* The other player's fingerprint of the machine at the start of a frame. */
void main_netplay_peer_state_hash(auint frame, uint32 hash);
/* Desync repair. Host: the shared machine state at a frame whose inputs are
** all known (data is malloc'ed). Guest: apply the host's state for that frame;
** returns 0 when applied or waiting for that frame, 1 to ask again later, 2 to
** give up. Events: the guest repaired at that frame, or repair failed. */
boole main_netplay_repair_build(uint8 **data, auint *size, auint *frame);
auint main_netplay_repair_apply(auint frame, uint8 const *data, auint size);
#define NETPLAY_REPAIR_EVENT_DONE   1U
#define NETPLAY_REPAIR_EVENT_FAILED 2U
void main_netplay_repair_event(auint event, auint frame);

#ifdef __cplusplus
}
#endif

#endif

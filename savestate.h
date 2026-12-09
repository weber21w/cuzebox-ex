#ifndef SAVESTATE_H
#define SAVESTATE_H

#include "types.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SAVESTATE_SLOT_COUNT		10U
#define SAVESTATE_DEFAULT_CHECKPOINTS	32U

typedef struct{
	uint8	*data;
	auint	size;
} savestate_blob_t;

void	savestate_init(void);
void	savestate_shutdown(void);

void	savestate_set_slot(auint slot);
auint	savestate_get_slot(void);

boole	savestate_capture_to_mem(savestate_blob_t *blob);
void	savestate_free_blob(savestate_blob_t *blob);
boole	savestate_restore_from_mem(savestate_blob_t const *blob);
/* Only replay checkpoint restoration may preserve active movie hooks. */
boole savestate_restore_replay_from_mem(savestate_blob_t const *blob);
/* Full structural validation without mutating the emulated machine. */
boole savestate_validate_blob(savestate_blob_t const *blob);

boole	savestate_save_slot(auint slot);
boole	savestate_load_slot(auint slot);
boole	savestate_slot_exists(auint slot);

void	savestate_checkpoint_clear(void);
boole	savestate_checkpoint_capture(auint frame);
boole	savestate_checkpoint_restore_at_or_before(auint frame, auint *loaded_frame);
/* The parts of a frame's checkpoint that two netplay machines must share: all
** but the code ROM (both have the game), the SD file system and the ESP state,
** which belong to each machine. Extract allocates *data (free() it). Patch
** returns 0 when done, 1 when there is no checkpoint for that frame, and 2
** when the parts do not fit this build. */
boole	savestate_checkpoint_sync_extract(auint frame, uint8 **data, auint *size);
auint	savestate_checkpoint_sync_patch(auint frame, uint8 const *data, auint size);

#ifdef __cplusplus
}
#endif

#endif

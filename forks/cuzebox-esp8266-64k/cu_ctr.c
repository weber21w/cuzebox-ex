#include "cu_ctr.h"
#include "cu_kbd.h"
#include "cu_mouse.h"
#include "cu_multitap.h"

/* Fallback if header didn't define it */
#ifndef CU_MULTITAP_MAX_SLOTS
#define CU_MULTITAP_MAX_SLOTS 4U
#endif

/* SNES controller buttons */
#define CU_CTR_SNES_B        0U
#define CU_CTR_SNES_Y        1U
#define CU_CTR_SNES_SELECT   2U
#define CU_CTR_SNES_START    3U
#define CU_CTR_SNES_UP       4U
#define CU_CTR_SNES_DOWN     5U
#define CU_CTR_SNES_LEFT     6U
#define CU_CTR_SNES_RIGHT    7U
#define CU_CTR_SNES_A        8U
#define CU_CTR_SNES_X        9U
#define CU_CTR_SNES_LSH     10U
#define CU_CTR_SNES_RSH     11U


/* Current button state (low active) per port + slot */
static auint cu_ctr_buttons[2][CU_MULTITAP_MAX_SLOTS];

/* Latched button state per port (currently exposed slot) */
static auint cu_ctr_blatch[2];


/*
** Filters out mechanically impossible combinations in a button set
*/
static auint cu_ctr_mfilt(auint buttons)
{
	if ((buttons & (CU_CTR_SNES_M_UP | CU_CTR_SNES_M_DOWN)) == 0U){
		buttons |= CU_CTR_SNES_M_DOWN;
	}
	if ((buttons & (CU_CTR_SNES_M_LEFT | CU_CTR_SNES_M_RIGHT)) == 0U){
		buttons |= CU_CTR_SNES_M_RIGHT;
	}
	return buttons;
}


/*
** Resets controllers to all inactive.
*/
void cu_ctr_reset(void)
{
	auint i;
	auint s;

	/* Controller buttons are low active: 1 = released, 0 = pressed */
	for (i = 0U; i < 2U; i++){
		for (s = 0U; s < CU_MULTITAP_MAX_SLOTS; s++){
			cu_ctr_buttons[i][s] = 0xFFFFFFFFU;
		}
		cu_ctr_blatch[i] = 0xFFFFFFFFU;
	}
}


/*
** Accepting previous and currently written PORTA value, processes hardware
** related to the Uzebox's controllers. Returns the new PINA value.
**
** Notes:
**  - Keyboard & mouse routing logic is unchanged.
**  - When (kbd_enabled || mouse_enabled) gates a port, that port still uses
**    the active multitap slot (slot 0 by default).
*/
auint cu_ctr_process(auint prev, auint curr)
{
	auint chg  = prev ^ curr;
	auint rise = chg  & curr;
	auint i;
	auint ret = 0U;
	uint8 kbd_enabled   = cu_kbd_get_enabled();
	uint8 mouse_enabled = cu_mouse_get_enabled();

	if (kbd_enabled && !mouse_enabled){ /* only read P1 pad due to keyboard */
		ret = (cu_ctr_blatch[0] & 1U); /* write P1 current data bit */

		if (rise == 0x04U){ /* latch event, capture current state */
			auint slot0 = cu_multitap_get_active_slot(0U);
			if (slot0 >= CU_MULTITAP_MAX_SLOTS){
				slot0 = 0U;
			}
			cu_ctr_blatch[0] = cu_ctr_mfilt(cu_ctr_buttons[0][slot0]);
		}else if (rise == 0x08U){ /* Clock event (we already wrote current bit) */
			cu_ctr_blatch[0] >>= 1; /* get next bit into position */
		}

	}else if (!kbd_enabled && mouse_enabled){ /* no keyboard, but there is a mouse(emulated on P1) */
		ret = ((cu_ctr_blatch[1] & 1U) << 1); /* write P2 current data bit */

		if (rise == 0x04U){ /* latch */
			auint slot1 = cu_multitap_get_active_slot(1U);
			if (slot1 >= CU_MULTITAP_MAX_SLOTS){
				slot1 = 0U;
			}
			cu_ctr_blatch[1] = cu_ctr_mfilt(cu_ctr_buttons[1][slot1]);
		}else if (rise == 0x08U){ /* Clock command */
			cu_ctr_blatch[1] >>= 1;
		}

	}else if (kbd_enabled && mouse_enabled){
		/* don't use pad data for P1 or P2 as keyboard+mouse is present */
		/* Ports are effectively taken over by the dongle + mouse driver */
		/* Leave ret at 0U; cu_kbd/cu_mouse code will OR in what they need
		 * when cu_kbd_process/cu_mouse_process are called on PINA.
		 */
	}else{ /* no keyboard or mouse, populate both P1 and P2 with pad data */
		ret = ((cu_ctr_blatch[0] & 1U)     ) |
		      ((cu_ctr_blatch[1] & 1U) << 1);

		if (rise == 0x04U){  /* Latch command */
			auint slot0 = cu_multitap_get_active_slot(0U);
			auint slot1 = cu_multitap_get_active_slot(1U);

			if (slot0 >= CU_MULTITAP_MAX_SLOTS){
				slot0 = 0U;
			}
			if (slot1 >= CU_MULTITAP_MAX_SLOTS){
				slot1 = 0U;
			}

			for (i = 0U; i < 2U; i++){
				auint slot = (i == 0U) ? slot0 : slot1;
				cu_ctr_blatch[i] = cu_ctr_mfilt(cu_ctr_buttons[i][slot]);
			}

		}else if (rise == 0x08U){ /* Clock command */
			cu_ctr_blatch[0] >>= 1;
			cu_ctr_blatch[1] >>= 1;
		}
	}
	return ret;
}


/*
** INTERNAL SLOT-SELECTOR
** Helper: pick the currently active slot index for a port, clamped to range.
*/
static auint cu_ctr_get_active_slot_clamped(auint player)
{
	auint slot = cu_multitap_get_active_slot(player);
	if (slot >= CU_MULTITAP_MAX_SLOTS){
		slot = 0U;
	}
	return slot;
}


/*
** Sends current SNES controller state for a specific slot.
** The buttons are a combination of masks generated from the definitions.
**
** Note: buttons are active-high in the API, but stored inverted (low-active)
**       internally to match hardware.
*/
void cu_ctr_setsnes_slot(auint player, auint slot, auint buttons)
{
	if (player > 1U){ return; }
	if (slot >= CU_MULTITAP_MAX_SLOTS){ return; }
	cu_ctr_buttons[player][slot] = ~buttons;
}


/*
** Backwards-compatible API: sets buttons for slot 0 on the given player.
*/
void cu_ctr_setsnes(auint player, auint buttons)
{
	cu_ctr_setsnes_slot(player, 0U, buttons);
}


#ifdef ENABLE_ICAP
#ifndef ENABLE_IREP
/*
** Retrieves current SNES controller state. The buttons are a combination of
** masks generated from the definitions, for the currently active slot.
*/
void cu_ctr_getsnes(auint player, auint* buttons)
{
	auint slot;

	if (player > 1U){ return; }
	if (buttons == 0){ return; }

	slot = cu_ctr_get_active_slot_clamped(player);
	*buttons = ~cu_ctr_buttons[player][slot];
}
#endif
#endif


/*
** Sends state of single SNES controller button for a specific slot.
** The button is a single (non-mask) definition (bit index 0..11).
*/
void cu_ctr_setsnes_single_slot(auint player, auint slot, auint button, boole press)
{
	auint binv;

	if (player > 1U){ return; }
	if (slot >= CU_MULTITAP_MAX_SLOTS){ return; }
	if (button >= 32U){ return; } /* safety */

	binv = cu_ctr_buttons[player][slot];

	if (press){
		binv &= ~((auint)(1U) << button);
	}else{
		binv |=  ((auint)(1U) << button);
	}

	cu_ctr_buttons[player][slot] = binv;
}


/*
** Backwards-compatible API: single button state for slot 0.
*/
void cu_ctr_setsnes_single(auint player, auint button, boole press)
{
	cu_ctr_setsnes_single_slot(player, 0U, button, press);
}

/* cu_multitap.c */

#include "cu_multitap.h"

/* current active slot per SNES port (P1=0, P2=1) */
static auint cu_multitap_slot[CU_MULTITAP_MAX_PORTS];

void cu_multitap_reset(void)
{
	auint i;
	for (i = 0U; i < CU_MULTITAP_MAX_PORTS; i++) {
		cu_multitap_slot[i] = 0U;	/* default bridge = slot 0 */
	}
}

void cu_multitap_set_active_slot(auint port, auint slot)
{
	if (port >= CU_MULTITAP_MAX_PORTS) return;
	if (slot >= CU_MULTITAP_MAX_SLOTS) return;
	cu_multitap_slot[port] = slot;
}

auint cu_multitap_get_active_slot(auint port)
{
	if (port >= CU_MULTITAP_MAX_PORTS) return 0U;
	return cu_multitap_slot[port];
}

auint cu_multitap_select_buttons(auint port, auint const* slot_buttons)
{
	auint slot = cu_multitap_get_active_slot(port);
	if (slot >= CU_MULTITAP_MAX_SLOTS) slot = 0U;
	return slot_buttons[slot];
}

/* --- UzeBus binding ---------------------------------------------------- */
/*
** Multitap-select command format (proposed):
**
**   0b10 ppp ss0
**
**   bits 7-6 : 10 = multitap command
**   bits 5-3 : ppp = SNES port index (0=P1, 1=P2)
**   bits 2-1 : ss  = slot index (0..3)
**   bit  0   : 0   reserved
*/
#define UZEBUS_MTAP_CLASS_MASK   0xC0U
#define UZEBUS_MTAP_CLASS_VAL    0x80U  /* 10xxxxxx */

void cu_multitap_uzebus_cmd(auint cmd)
{
	if ((cmd & UZEBUS_MTAP_CLASS_MASK) != UZEBUS_MTAP_CLASS_VAL) {
		return;
	}

	auint port = (cmd >> 3) & 0x07U;
	auint slot = (cmd >> 1) & 0x03U;

	cu_multitap_set_active_slot(port, slot);
}

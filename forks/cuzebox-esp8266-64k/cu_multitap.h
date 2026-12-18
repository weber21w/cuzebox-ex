/* cu_multitap.h */

#ifndef CU_MULTITAP_H
#define CU_MULTITAP_H

//#include "cuzebox.h"

#define CU_MULTITAP_MAX_PORTS  2U   /* P1, P2 */
#define CU_MULTITAP_MAX_SLOTS  4U   /* up to 4 devices per multitap */

void  cu_multitap_reset(void);

/* UzeBus control: select which slot is currently exposed on a given port */
void  cu_multitap_set_active_slot(auint port, auint slot);
auint cu_multitap_get_active_slot(auint port);

/* Helper: given per-slot button states, pick the one mapped to the port */
auint cu_multitap_select_buttons(auint port, auint const* slot_buttons);

/* Called from UzeBus core when a “select slot” command is received */
void  cu_multitap_uzebus_cmd(auint cmd);

#endif

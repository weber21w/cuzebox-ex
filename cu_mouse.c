/*
 *  SNES Mouse Emulation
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


#include "cu_mouse.h"

uint8 cu_mouse_enabled;
sint32 cu_mouse_dx, cu_mouse_dy;
uint8 cu_mouse_buttons;
uint8 cu_mouse_scale;
static boole cu_mouse_hide_host_cursor = TRUE;
static boole cu_mouse_rom_hint = FALSE;
static boole cu_mouse_trap_host_cursor;
static auint cu_mouse_model = CU_MOUSE_MODEL_HYPERKIN;
static auint cu_mouse_speed;

void cu_adjust_mouse_scale(){ /* TODO replace the implementation in main.c, */
/* TODO have keyboard ctrl+alt+m toggle mouse sensitivity */
     cu_mouse_scale++;
     if(cu_mouse_scale == 1U){ /* mouse just disabled */
      cu_mouse_enabled = 1U;
      print_unf("SNES Mouse Enabled(overriding P1)\n");
     }else if(cu_mouse_scale == 6U){ /* wrapped around sensitivity, disable(user can re-enable and go back through scale) */
      cu_mouse_enabled = 0U;
      cu_mouse_scale = 0U;
      print_unf("SNES Mouse Disabled(P1 restored)\n");
     }else
      print_message("SNES Mouse Sensitivity: %d\n", cu_mouse_scale);
}


auint cu_mouse_encode_delta(int d){
 uint8 result;
 if (d < 0){
   result = 0;
   d = -d;
 }else
  result = 1;

 if (d > 127)
  d = 127;
 if (!(d & 64))
  result |= 2;
 if (!(d & 32))
  result |= 4;
 if (!(d & 16))
  result |= 8;
 if (!(d & 8))
  result |= 16;
 if (!(d & 4))
  result |= 32;
 if (!(d & 2))
  result |= 64;
 if (!(d & 1))
  result |= 128;
 return result & 0xFF;
}


void cu_mouse_update(){

// if (cu_mouse_enabled){
//  if ((ev->type) == SDL_MOUSEMOTION){ /* http://www.repairfaq.org/REPAIR/F_SNES.html we always report "low sensitivity" */

// cu_mouse_buttons = SDL_GetRelativeMouseState(&cu_mouse_dx,&cu_mouse_dy);
// cu_mouse_dx >>= cu_mouse_scale;
// cu_mouse_dy >>= cu_mouse_scale;

// if (guicore_getflags() & 0x0001U){ /* GUICORE_FULLSCREEN HACK TODO */
//  SDL_WarpMouseInWindow(guicore_window,400,300); /* keep mouse centered so it doesn't get stuck on the edge of the screen... */
//  SDL_GetRelativeMouseState(&cu_mouse_dx,&cu_mouse_dy); /*...and immediately consume the bogus motion event it generated. */
// }
//  }
// }

}



auint cu_mouse_process(auint prev, auint curr){
/*
 buttons[0] = (encode_delta(cu_mouse_dx) << 24) | (encode_delta(cu_mouse_dy) << 16) | 0x7FFF;
 if (cu_mouse_buttons & SDL_BUTTON_LMASK)
  buttons[0] &= ~(1<<9);
 if (cu_mouse_buttons & SDL_BUTTON_RMASK)
  buttons[0] &= ~(1<<8);
*/
 return curr;
}


auint  cu_mouse_get_enabled(void){
 return cu_mouse_enabled;
}


void cu_mouse_set_enabled(uint8 val){
 cu_mouse_enabled = val;
}


auint  cu_mouse_get_buttons(void){
 return cu_mouse_buttons;
}


void cu_mouse_set_buttons(uint8 val){
 cu_mouse_buttons = val;
}


auint  cu_mouse_get_scale(void){
 return cu_mouse_scale;
}


void cu_mouse_set_scale(uint8 val){
 cu_mouse_scale = val;
}


void  cu_mouse_get_position(sint32 *mx, sint32 *my){
 *mx = cu_mouse_dx;
 *my = cu_mouse_dy;
}


void cu_mouse_set_position(sint32 mx, sint32 my){
 cu_mouse_dx = mx;
 cu_mouse_dy = my;
}


boole cu_mouse_get_hide_host_cursor(void){
 return cu_mouse_hide_host_cursor;
}


void cu_mouse_set_hide_host_cursor(boole val){
 cu_mouse_hide_host_cursor = val ? TRUE : FALSE;
}


boole cu_mouse_get_rom_hint(void){
 return cu_mouse_rom_hint;
}


void cu_mouse_set_rom_hint(boole val){
 cu_mouse_rom_hint = val ? TRUE : FALSE;
}


boole cu_mouse_get_trap_host_cursor(void){
 return cu_mouse_trap_host_cursor;
}


void cu_mouse_set_trap_host_cursor(boole val){
 cu_mouse_trap_host_cursor = val ? TRUE : FALSE;
}


auint cu_mouse_get_model(void){
 return cu_mouse_model;
}


void cu_mouse_set_model(auint model){
 cu_mouse_model = (model == CU_MOUSE_MODEL_NINTENDO) ? CU_MOUSE_MODEL_NINTENDO : CU_MOUSE_MODEL_HYPERKIN;
}


auint cu_mouse_get_speed(void){
 return cu_mouse_speed;
}


void cu_mouse_set_speed(auint speed){
 cu_mouse_speed = (speed <= 2U) ? speed : 0U;
}


auint cu_mouse_report_speed(auint speed){
 return (cu_mouse_model == CU_MOUSE_MODEL_NINTENDO) ? (speed & 3U) % 3U : 0U;
}


auint cu_mouse_next_speed(auint speed){
 if (cu_mouse_model != CU_MOUSE_MODEL_NINTENDO){ return 0U; }
 return (speed >= 2U) ? 0U : (speed + 1U);
}


/* Medium and high speed tables for low-speed magnitudes 0-7, from the
** nesdev.org Super NES Mouse page; larger magnitudes clamp to the last entry. */
static const uint8 cu_mouse_speed_table[2][8] = {
 { 0U, 1U, 2U, 3U,  8U, 10U, 12U, 21U },
 { 0U, 1U, 4U, 9U, 12U, 20U, 24U, 28U }
};

sint32 cu_mouse_apply_speed(sint32 d, auint speed){
 sint32 mag = (d < 0) ? -d : d;
 if ((speed == 0U) || (speed > 2U)){ return d; }
 mag = (sint32)cu_mouse_speed_table[speed - 1U][(mag > 7) ? 7 : mag];
 return (d < 0) ? -mag : mag;
}

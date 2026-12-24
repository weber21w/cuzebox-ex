/*
 *  Game input processing
 *
 *  Copyright (C) 2016 - 2018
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



#include "ginput.h"
#include <string.h>
#include <stdio.h>
#include "cu_ctr.h"
#include "cu_kbd.h"
#include "cu_mic.h"
#include "cu_mouse.h"
#include "cu_gun.h"
#include "cu_multitap.h"
#include "cu_vdev.h"
#if defined(__EMSCRIPTEN__) || defined(TARGET_EMSCRIPTEN)
#include <emscripten.h>
#endif

extern auint guicore_getflags(void);
extern SDL_Window*   guicore_window;

/* Request Uzem style keymapping */
static boole ginput_kbuzem = FALSE;

/* Directing keyboard input to Player 2 (for two redirect keys) */
static boole ginput_kbp2_0 = FALSE;
static boole ginput_kbp2_1 = FALSE;

/* Request 2 players controller allocation */
static boole ginput_2palloc = FALSE;

/* Raw host-side state used by virtual devices */
static auint ginput_host_kb_buttons = 0U;
static auint ginput_host_ctr_buttons[GINPUT_MAX_CONTROLLERS] = {0U};
static sint32 ginput_host_mouse_dx = 0;
static sint32 ginput_host_mouse_dy = 0;
static auint ginput_host_mouse_buttons = 0U;
static char ginput_identity[GINPUT_MAX_CONTROLLERS][GINPUT_IDENTITY_CAP];
static boole ginput_mapping_capture = FALSE;
static auint ginput_shortcut_mask[GINPUT_MAX_CONTROLLERS];
static ginput_controller_options_t ginput_options[GINPUT_MAX_CONTROLLERS];
static boole ginput_gui_capture_enabled = FALSE;
static auint ginput_gui_capture_slot = 0U;

static auint ginput_host_button_bit_from_keysym(int key)
{
 switch (key){
  case SDLK_LEFT:   return CU_CTR_SNES_M_LEFT;
  case SDLK_RIGHT:  return CU_CTR_SNES_M_RIGHT;
  case SDLK_UP:     return CU_CTR_SNES_M_UP;
  case SDLK_DOWN:   return CU_CTR_SNES_M_DOWN;
  case SDLK_q:      return ginput_kbuzem ? 0U : CU_CTR_SNES_M_Y;
  case SDLK_w:      return ginput_kbuzem ? 0U : CU_CTR_SNES_M_X;
  case SDLK_a:      return ginput_kbuzem ? CU_CTR_SNES_M_A : CU_CTR_SNES_M_B;
  case SDLK_s:      return ginput_kbuzem ? CU_CTR_SNES_M_B : CU_CTR_SNES_M_A;
  case SDLK_y:      return ginput_kbuzem ? CU_CTR_SNES_M_Y : 0U;
  case SDLK_z:      return ginput_kbuzem ? CU_CTR_SNES_M_Y : 0U;
  case SDLK_x:      return ginput_kbuzem ? CU_CTR_SNES_M_X : 0U;
  case SDLK_SPACE:  return CU_CTR_SNES_M_SELECT;
  case SDLK_TAB:    return CU_CTR_SNES_M_SELECT;
  case SDLK_RETURN: return CU_CTR_SNES_M_START;
  case SDLK_LSHIFT: return CU_CTR_SNES_M_LSH;
  case SDLK_RSHIFT: return CU_CTR_SNES_M_RSH;
  default:          return 0U;
 }
}

static void ginput_host_set_keyboard_key(int key, boole press)
{
 auint bit = ginput_host_button_bit_from_keysym(key);
 if (bit == 0U){ return; }
 if (press){ ginput_host_kb_buttons |= bit; }
 else{ ginput_host_kb_buttons &= ~bit; }
}


#ifndef USE_SDL1
/* Game controller objects */
static SDL_GameController* ginput_gamectr[GINPUT_MAX_CONTROLLERS] = {NULL};

/* Event ID for each game controller */
static auint ginput_gamectr_id[GINPUT_MAX_CONTROLLERS] = {0U};

/* Directional moves collected from digital inputs */
static boole ginput_gamectr_ddig[2][4];

/* Directional moves collected from analog inputs */
static boole ginput_gamectr_dana[2][4];

#ifndef HEADLESS
/* Controller name when no name string is available */
static const char ginput_ctr_noname[] = "<no name>";
#endif
/* Game controller DB filename */
static const char ginput_gctr_filename[] = "gamecontrollerdb.txt";
static asint ginput_gctr_loadmappings_path(char const* path, boole report);
#endif



#ifndef USE_SDL1

/*
** Returns controller name string for the given controller. Returns no-name
** string if it is nonexistent.
*/
#ifndef HEADLESS
static const char* ginput_gctr_name(auint i)
{
 const char* tstr;
 if (i >= GINPUT_MAX_CONTROLLERS){ return &(ginput_ctr_noname[0]); }
 if (ginput_gamectr[i] == NULL){ return &(ginput_ctr_noname[0]); }
 tstr = SDL_GameControllerName(ginput_gamectr[i]);
 if (tstr == NULL){ return &(ginput_ctr_noname[0]); }
 return tstr;
}
#endif

static auint ginput_gctr_getslot_from_id(SDL_JoystickID jid)
{
 for (auint i = 0U; i < GINPUT_MAX_CONTROLLERS; ++i){
  if (ginput_gamectr[i] && jid == (SDL_JoystickID)ginput_gamectr_id[i]){ return i; }
 }
 return GINPUT_MAX_CONTROLLERS;
}

static auint ginput_gctr_player_from_slot(auint slot)
{
 if (slot >= 2U){ return 2U; }
 if (!ginput_2palloc){ return 0U; }
 if (ginput_gamectr[1] == NULL){ return 1U; }
 if (slot == 1U){ return 1U; }
 return 0U;
}

static void ginput_clear_player_controller_state(auint player)
{
 auint i;
 if (player >= 2U){ return; }
 for (i = 0U; i < 4U; i++){
  ginput_gamectr_ddig[player][i] = FALSE;
  ginput_gamectr_dana[player][i] = FALSE;
 }
 if ((player == 0U) && cu_mouse_get_enabled()){ return; }
 if ((player == 1U) && cu_kbd_get_enabled()){ return; }
 cu_ctr_setsnes_single(player, CU_CTR_SNES_LEFT,  FALSE);
 cu_ctr_setsnes_single(player, CU_CTR_SNES_RIGHT, FALSE);
 cu_ctr_setsnes_single(player, CU_CTR_SNES_UP,    FALSE);
 cu_ctr_setsnes_single(player, CU_CTR_SNES_DOWN,  FALSE);
 cu_ctr_setsnes_single(player, CU_CTR_SNES_A,     FALSE);
 cu_ctr_setsnes_single(player, CU_CTR_SNES_B,     FALSE);
 cu_ctr_setsnes_single(player, CU_CTR_SNES_X,     FALSE);
 cu_ctr_setsnes_single(player, CU_CTR_SNES_Y,     FALSE);
 cu_ctr_setsnes_single(player, CU_CTR_SNES_LSH,   FALSE);
 cu_ctr_setsnes_single(player, CU_CTR_SNES_RSH,   FALSE);
 cu_ctr_setsnes_single(player, CU_CTR_SNES_START, FALSE);
 cu_ctr_setsnes_single(player, CU_CTR_SNES_SELECT,FALSE);
}

static void ginput_host_set_controller_button(auint slot, auint bit, boole press)
{
 if (slot >= GINPUT_MAX_CONTROLLERS){ return; }
 if (press){ ginput_host_ctr_buttons[slot] |= bit; }
 else{ ginput_host_ctr_buttons[slot] &= ~bit; }
}

static void ginput_host_set_controller_dir(auint slot, auint bit, boole press)
{
 ginput_host_set_controller_button(slot, bit, press);
}

/*
** Returns player number (0 or 1) for which the game controller event should
** apply. If there is one controller, it is for Player 2 when 2 player mode is
** enabled.
*/
static auint ginput_gctr_getplayer(SDL_Event const* ev)
{
 SDL_JoystickID jid = (ev->type == SDL_JOYAXISMOTION) ? ev->jaxis.which : ev->cbutton.which;
 return ginput_gctr_player_from_slot(ginput_gctr_getslot_from_id(jid));
}


/*
** Prints out controller identification for players
*/
static void ginput_gctr_printid(auint player, auint cid)
{
 if (ginput_gamectr[cid] != NULL){
  print_message("Player %u controller id: %u name: %s\n",
      player,
      ginput_gamectr_id[cid],
      ginput_gctr_name(cid));
 }
}


/*
** Prints out player - controller allocation
*/
static void ginput_gctr_printalloc(void)
{
 if (ginput_2palloc){
  if (ginput_gamectr[1] == NULL){
   ginput_gctr_printid(2U, 0U); /* Only controller is for Player 2 */
  }else{
   ginput_gctr_printid(1U, 0U); /* Controller 0 is for Player 1 */
   ginput_gctr_printid(2U, 1U); /* Controller 1 is for Player 2 */
  }
 }else{
  ginput_gctr_printid(1U, 0U); /* Controller 0 is for Player 1 */
  ginput_gctr_printid(1U, 1U); /* Controller 1 is for Player 1 */
 }
}


/*
** Loads game controller config. from path along with optional reporting.
*/
static asint ginput_gctr_loadmappings_path(char const* path, boole report)
{
 asint n;
 if ((path == NULL) || (path[0] == 0)){ return -1; }
 n = SDL_GameControllerAddMappingsFromFile(path);
 if (report){
  print_message("Load game controller mappings:\n    %s\n    ", path);
  if (n < 0){ print_unf("could not open\n"); }
  else{       print_message("contained %i entries\n", n); }
 }
 return n;
}

#endif

static asint ginput_reload_controllerdb_core(char const* path, boole report)
{
#ifndef HEADLESS
#ifndef USE_SDL1
 char  sbuf[1024];
 auint i = 0U;
 auint j = 0U;
 asint n;
 if ((path == NULL) || (path[0] == 0)){ return -1; }
 n = ginput_gctr_loadmappings_path(path, report);
 if (n >= 0){ return n; }
 while ((path[i] != 0) && (i < (sizeof(sbuf) - 1U))){
  sbuf[i] = path[i];
  i++;
 }
 if ((i != 0U) && (sbuf[i - 1U] != '/') && (sbuf[i - 1U] != '\\')){
  if (i >= (sizeof(sbuf) - 1U)){ return n; }
  sbuf[i++] = '/';
 }
 while ((ginput_gctr_filename[j] != 0) && (i < (sizeof(sbuf) - 1U))){
  sbuf[i++] = ginput_gctr_filename[j++];
 }
 sbuf[i] = 0;
 if (strcmp(sbuf, path) == 0){ return n; }
 return ginput_gctr_loadmappings_path(sbuf, report);
#else
 (void)path;
 (void)report;
 return -2;
#endif
#else
 (void)path;
 (void)report;
 return -2;
#endif
}

asint ginput_reload_controllerdb(char const* path)
{
 return ginput_reload_controllerdb_core(path, TRUE);
}

asint ginput_reload_controllerdb_quiet(char const* path)
{
 return ginput_reload_controllerdb_core(path, FALSE);
}

#ifndef USE_SDL1
static void ginput_open_controller(auint device)
{
 SDL_GameController* pad;
 SDL_Joystick* joy;
 char identity[GINPUT_IDENTITY_CAP];
 auint slot = GINPUT_MAX_CONTROLLERS;
 if (!SDL_IsGameController((int)device)){ return; }
 if (ginput_gctr_getslot_from_id(SDL_JoystickGetDeviceInstanceID((int)device)) < GINPUT_MAX_CONTROLLERS){ return; }
 pad = SDL_GameControllerOpen((int)device);
 if (!pad){ return; }
 joy = SDL_GameControllerGetJoystick(pad);
 SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(joy), identity, 33);
#if SDL_VERSION_ATLEAST(2, 0, 14)
 {
  char const* serial = SDL_GameControllerGetSerial(pad);
  if (serial && serial[0]){
   static char const hex[] = "0123456789abcdef";
   auint pos = 33U; identity[32] = ':';
   while (*serial && pos + 2U < sizeof(identity)){
    unsigned char c = (unsigned char)*serial++;
    identity[pos++] = hex[c >> 4]; identity[pos++] = hex[c & 15U];
   }
   identity[pos] = 0;
  }
 }
#endif
 for (auint i = 0U; i < GINPUT_MAX_CONTROLLERS; ++i){
  if (!ginput_gamectr[i] && strcmp(identity, ginput_identity[i]) == 0){ slot = i; break; }
 }
 if (slot == GINPUT_MAX_CONTROLLERS){
  for (auint i = 0U; i < GINPUT_MAX_CONTROLLERS; ++i){
   if (!ginput_gamectr[i] && !ginput_identity[i][0]){ slot = i; break; }
  }
 }
 /* All remembered slots occupied: do not silently steal a disconnected pad's assignment. */
 if (slot == GINPUT_MAX_CONTROLLERS){ SDL_GameControllerClose(pad); return; }
 ginput_gamectr[slot] = pad;
 ginput_gamectr_id[slot] = (auint)SDL_JoystickInstanceID(joy);
 snprintf(ginput_identity[slot], GINPUT_IDENTITY_CAP, "%s", identity);
 print_message("Controller %u: %s\n", (unsigned)(slot + 1U), SDL_GameControllerName(pad));
}
#endif

void ginput_set_controller_identity(auint slot, char const* identity)
{
 if (slot >= GINPUT_MAX_CONTROLLERS){ return; }
 snprintf(ginput_identity[slot], GINPUT_IDENTITY_CAP, "%s", identity ? identity : "");
}

char const* ginput_get_controller_identity(auint slot)
{
 return slot < GINPUT_MAX_CONTROLLERS ? ginput_identity[slot] : "";
}

void ginput_set_controller_options(auint slot, ginput_controller_options_t options)
{
 if (slot >= GINPUT_MAX_CONTROLLERS){ return; }
 if (options.deadzone < 5U){ options.deadzone = 5U; }
 if (options.deadzone > 95U){ options.deadzone = 95U; }
 ginput_options[slot] = options;
}

ginput_controller_options_t ginput_get_controller_options(auint slot)
{
 ginput_controller_options_t defaults = {TRUE, 50U};
 if (slot >= GINPUT_MAX_CONTROLLERS || !ginput_options[slot].deadzone){ return defaults; }
 return ginput_options[slot];
}

int ginput_get_controller_device_index(auint slot)
{
#ifndef USE_SDL1
 if (slot >= GINPUT_MAX_CONTROLLERS || !ginput_gamectr[slot]){ return -1; }
 for (int i = 0; i < SDL_NumJoysticks(); ++i){
  if (SDL_JoystickGetDeviceInstanceID(i) == (SDL_JoystickID)ginput_gamectr_id[slot]){ return i; }
 }
#else
 (void)slot;
#endif
 return -1;
}

void ginput_forget_disconnected_controllers(void)
{
 for (auint i = 0; i < GINPUT_MAX_CONTROLLERS; ++i){
  if (!ginput_get_controller_present(i)){ ginput_identity[i][0] = 0; }
 }
#ifndef USE_SDL1
 for (int i = 0; i < SDL_NumJoysticks(); ++i){ ginput_open_controller((auint)i); }
#endif
}

void ginput_set_controller_shortcut_mask(auint slot, auint mask)
{
 if (slot >= GINPUT_MAX_CONTROLLERS){ return; }
 ginput_shortcut_mask[slot] = mask;
#ifndef USE_SDL1
 auint player = ginput_gctr_player_from_slot(slot);
 if (player < 2U){
  for (auint bit = 0; bit < 12U; ++bit){
   if (!(mask & (1U << bit))){ continue; }
   cu_ctr_setsnes_single(player, bit, FALSE);
   if (bit >= 4U && bit <= 7U){
    static auint const direction[4] = {2U, 3U, 0U, 1U};
    ginput_gamectr_ddig[player][direction[bit - 4U]] = FALSE;
    ginput_gamectr_dana[player][direction[bit - 4U]] = FALSE;
   }
  }
 }
#endif
}

void ginput_set_mapping_capture(boole enable)
{
 if (enable && !ginput_mapping_capture){
#ifndef USE_SDL1
  ginput_clear_player_controller_state(0U); ginput_clear_player_controller_state(1U);
#endif
 }
 ginput_mapping_capture = enable;
}

boole ginput_mapping_capture_active(void){ return ginput_mapping_capture; }

boole ginput_gameplay_controller_buttons(auint slot, auint* buttons)
{
 if (!ginput_host_get_controller_buttons(slot, buttons)){ return FALSE; }
 *buttons &= ~ginput_shortcut_mask[slot];
 if (ginput_mapping_capture || (ginput_gui_capture_enabled && slot == ginput_gui_capture_slot)){ *buttons = 0U; }
 return TRUE;
}

/*
** Initializes input component. Always succeeds (it may just fail to find any
** input device, the emulator however might still run a demo not needing any).
*/
void  ginput_init(void)
{
#ifdef HEADLESS
 return;
#endif
#ifndef USE_SDL1
 auint         i;
 auint         j;
 char          sbuf[1024];
 char*         bpat;
#endif

#ifndef USE_SDL1

 for (j = 0U; j < 2U; j++){
  ginput_host_ctr_buttons[j] = 0U;
  for (i = 0U; i < 4U; i++){
   ginput_gamectr_ddig[j][i] = FALSE;
   ginput_gamectr_dana[j][i] = FALSE;
  }
 }
 ginput_host_kb_buttons = 0U;
 ginput_host_mouse_dx = 0;
 ginput_host_mouse_dy = 0;
 ginput_host_mouse_buttons = 0U;

 /* Load game controller mappings (if such a file is present) */

 bpat = SDL_GetBasePath();
 i = 0U;
 if (bpat != NULL){
  while (bpat[i] != 0){
   sbuf[i] = bpat[i];
   i++;
   if (i == 1023U){ break; }
  }
  SDL_free(bpat);
 }
 j = 0U;
 while (ginput_gctr_filename[j] != 0){
  if (i == 1023U){ break; }
  sbuf[i] = ginput_gctr_filename[j];
  i++;
  j++;
 }
 sbuf[i] = 0;
 ginput_gctr_loadmappings_path(&(sbuf[0]), TRUE);
#ifdef PATH_GAMECONTROLLERDB
 ginput_gctr_loadmappings_path(PATH_GAMECONTROLLERDB, TRUE);
#endif

 /* Match saved identities before allocating new slots. */
 for (i = 0U; i < (auint)SDL_NumJoysticks(); ++i){ ginput_open_controller(i); }
 j = (ginput_gamectr[0] != NULL) + (ginput_gamectr[1] != NULL);

 /* If there are 2 game controllers, start in 2 player mode, otherwise assume
 ** 1 player initially. */

 ginput_2palloc = (j >= 2U);
 ginput_gctr_printalloc();

#endif
}



/*
** Frees / destroys input component.
*/
void  ginput_quit(void)
{
#ifndef USE_SDL1
 auint i;
#endif

#ifndef USE_SDL1

 /* Close game controller or controllers */

 for (i = 0U; i < GINPUT_MAX_CONTROLLERS; i++){
  if (ginput_gamectr[i] != NULL){
   SDL_GameControllerClose(ginput_gamectr[i]);
   ginput_gamectr[i] = NULL;
   ginput_host_ctr_buttons[i] = 0U;
  }
 }
#endif
}



/*
** Forwards SDL events to emulated game controllers.
*/
void  ginput_sendevent(SDL_Event const* ev)
{

 boole press = FALSE;
 auint player = 0U;

 if ((ev->type) == SDL_KEYDOWN || (ev->type) == SDL_KEYUP){
  press = ((ev->type) == SDL_KEYDOWN);
  ginput_host_set_keyboard_key(ev->key.keysym.sym, press);
  if (!cu_kbd_capture_active() && (ev->key.keysym.sym == SDLK_RCTRL)){
   cu_mic_set_ptt_pressed(press);
  }
  press = FALSE;
 }

 /* Keyboard input: Player 1 */
 if(cu_kbd_capture_active() && ((ev->type) == SDL_KEYDOWN || (ev->type) == SDL_KEYUP)){
  cu_kbd_handle_key(ev);
 }else if ( (((ev->type) == SDL_KEYDOWN) ||
      ((ev->type) == SDL_KEYUP))){ /* skip key interpretation if keyboard capture is enabled */
 
 if ((ev->type) == SDL_KEYDOWN){ press = TRUE; }
  if ( (ginput_kbp2_0) ||
       (ginput_kbp2_1) ){ player = 1U; }

  /* Note: For SDL2 the scancode has more sense here, but SDL1 does not
  ** support that. This solution works for now on both. For the Uzem
  ** keymapping both Y and Z triggers SNES_Y, so it remains useful on both a
  ** QWERTY and a QWERTZ keyboard. */

  switch (ev->key.keysym.sym){
   case SDLK_RALT:
    ginput_kbp2_0 = press; /* AltGr down => Keyboard input goes to P2 */
    break;
   case SDLK_LALT:
    ginput_kbp2_1 = press; /* Alt down => Keyboard input goes to P2 */
    break;
   case SDLK_LEFT:
#ifndef USE_SDL1
    ginput_gamectr_ddig[player][0] = press;
#else
    cu_ctr_setsnes_single(player, CU_CTR_SNES_LEFT, press);
#endif
    break;
   case SDLK_RIGHT:
#ifndef USE_SDL1
    ginput_gamectr_ddig[player][1] = press;
#else
    cu_ctr_setsnes_single(player, CU_CTR_SNES_RIGHT, press);
#endif
    break;
   case SDLK_UP:
#ifndef USE_SDL1
    ginput_gamectr_ddig[player][2] = press;
#else
    cu_ctr_setsnes_single(player, CU_CTR_SNES_UP, press);
#endif
    break;
   case SDLK_DOWN:
#ifndef USE_SDL1
    ginput_gamectr_ddig[player][3] = press;
#else
    cu_ctr_setsnes_single(player, CU_CTR_SNES_DOWN, press);
#endif
    break;
   case SDLK_q:
    if (!ginput_kbuzem){ cu_ctr_setsnes_single(player, CU_CTR_SNES_Y, press); }
    break;
   case SDLK_w:
    if (!ginput_kbuzem){ cu_ctr_setsnes_single(player, CU_CTR_SNES_X, press); }
    break;
   case SDLK_a:
    if (!ginput_kbuzem){ cu_ctr_setsnes_single(player, CU_CTR_SNES_B, press); }
    if ( ginput_kbuzem){ cu_ctr_setsnes_single(player, CU_CTR_SNES_A, press); }
    break;
   case SDLK_s:
    if (!ginput_kbuzem){ cu_ctr_setsnes_single(player, CU_CTR_SNES_A, press); }
    if ( ginput_kbuzem){ cu_ctr_setsnes_single(player, CU_CTR_SNES_B, press); }
    break;
   case SDLK_y:
    if ( ginput_kbuzem){ cu_ctr_setsnes_single(player, CU_CTR_SNES_Y, press); }
    break;
   case SDLK_z:
    if ( ginput_kbuzem){ cu_ctr_setsnes_single(player, CU_CTR_SNES_Y, press); }
    break;
   case SDLK_x:
    if ( ginput_kbuzem){ cu_ctr_setsnes_single(player, CU_CTR_SNES_X, press); }
    break;
   case SDLK_SPACE:
    cu_ctr_setsnes_single(player, CU_CTR_SNES_SELECT, press);
    break;
   case SDLK_TAB:
    cu_ctr_setsnes_single(player, CU_CTR_SNES_SELECT, press);
    break;
   case SDLK_RETURN:
    cu_ctr_setsnes_single(player, CU_CTR_SNES_START, press);
    break;
   case SDLK_LSHIFT:
    cu_ctr_setsnes_single(player, CU_CTR_SNES_LSH, press);
    break;
   case SDLK_RSHIFT:
    cu_ctr_setsnes_single(player, CU_CTR_SNES_RSH, press);
    break;
   default:
    break;
  }

 }

#ifndef USE_SDL1

 if (ev->type == SDL_CONTROLLERDEVICEADDED){ ginput_open_controller((auint)ev->cdevice.which); }
 if (ev->type == SDL_CONTROLLERDEVICEREMOVED){
  auint slot = ginput_gctr_getslot_from_id(ev->cdevice.which);
  if (slot < GINPUT_MAX_CONTROLLERS){
   ginput_clear_player_controller_state(ginput_gctr_player_from_slot(slot));
   SDL_GameControllerClose(ginput_gamectr[slot]); ginput_gamectr[slot] = NULL;
   ginput_host_ctr_buttons[slot] = 0U;
  }
 }

 /* Controller input */

 if ( ((ev->type) == SDL_CONTROLLERBUTTONDOWN) ||
      ((ev->type) == SDL_CONTROLLERBUTTONUP)){

  auint host_slot = ginput_gctr_getslot_from_id(ev->cbutton.which);
  player = ginput_gctr_getplayer(ev);
  if ((ev->type) == SDL_CONTROLLERBUTTONDOWN){ press = TRUE; }

  switch (ev->cbutton.button){
   case SDL_CONTROLLER_BUTTON_DPAD_LEFT:          ginput_host_set_controller_dir(host_slot, CU_CTR_SNES_M_LEFT, press); break;
   case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:         ginput_host_set_controller_dir(host_slot, CU_CTR_SNES_M_RIGHT, press); break;
   case SDL_CONTROLLER_BUTTON_DPAD_UP:            ginput_host_set_controller_dir(host_slot, CU_CTR_SNES_M_UP, press); break;
   case SDL_CONTROLLER_BUTTON_DPAD_DOWN:          ginput_host_set_controller_dir(host_slot, CU_CTR_SNES_M_DOWN, press); break;
   case SDL_CONTROLLER_BUTTON_Y:                  ginput_host_set_controller_button(host_slot, CU_CTR_SNES_M_X, press); break;
   case SDL_CONTROLLER_BUTTON_X:                  ginput_host_set_controller_button(host_slot, CU_CTR_SNES_M_Y, press); break;
   case SDL_CONTROLLER_BUTTON_B:                  ginput_host_set_controller_button(host_slot, CU_CTR_SNES_M_A, press); break;
   case SDL_CONTROLLER_BUTTON_A:                  ginput_host_set_controller_button(host_slot, CU_CTR_SNES_M_B, press); break;
   case SDL_CONTROLLER_BUTTON_BACK:               ginput_host_set_controller_button(host_slot, CU_CTR_SNES_M_SELECT, press); break;
#ifndef HANDHELD_GUIDE_MENU
   case SDL_CONTROLLER_BUTTON_GUIDE:              ginput_host_set_controller_button(host_slot, CU_CTR_SNES_M_SELECT, press); break;
#endif
   case SDL_CONTROLLER_BUTTON_START:              ginput_host_set_controller_button(host_slot, CU_CTR_SNES_M_START, press); break;
   case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:       ginput_host_set_controller_button(host_slot, CU_CTR_SNES_M_LSH, press); break;
   case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:      ginput_host_set_controller_button(host_slot, CU_CTR_SNES_M_RSH, press); break;
   default: break;
  }

  if (player < 2U && !ginput_mapping_capture &&
      (!ginput_gui_capture_enabled || host_slot != ginput_gui_capture_slot) &&
      (!cu_kbd_get_enabled() || player != 1)){ /* ignore P2 input if the keyboard dongle is enabled */

   switch (ev->cbutton.button){
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT:
     ginput_gamectr_ddig[player][0] = press;
     ginput_host_set_controller_dir(host_slot, CU_CTR_SNES_M_LEFT, press);
     break;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT:
     ginput_gamectr_ddig[player][1] = press;
     ginput_host_set_controller_dir(host_slot, CU_CTR_SNES_M_RIGHT, press);
     break;
    case SDL_CONTROLLER_BUTTON_DPAD_UP:
     ginput_gamectr_ddig[player][2] = press;
     ginput_host_set_controller_dir(host_slot, CU_CTR_SNES_M_UP, press);
     break;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN:
     ginput_gamectr_ddig[player][3] = press;
     ginput_host_set_controller_dir(host_slot, CU_CTR_SNES_M_DOWN, press);
     break;
    case SDL_CONTROLLER_BUTTON_Y: /* X-Y swapped due to SDL2 layout corresponding to XBox360 */
     cu_ctr_setsnes_single(player, CU_CTR_SNES_X, press);
     ginput_host_set_controller_button(host_slot, CU_CTR_SNES_M_X, press);
     break;
    case SDL_CONTROLLER_BUTTON_X: /* X-Y swapped due to SDL2 layout corresponding to XBox360 */
     cu_ctr_setsnes_single(player, CU_CTR_SNES_Y, press);
     ginput_host_set_controller_button(host_slot, CU_CTR_SNES_M_Y, press);
     break;
    case SDL_CONTROLLER_BUTTON_B: /* A-B swapped due to SDL2 layout corresponding to XBox360 */
     cu_ctr_setsnes_single(player, CU_CTR_SNES_A, press);
     ginput_host_set_controller_button(host_slot, CU_CTR_SNES_M_A, press);
     break;
    case SDL_CONTROLLER_BUTTON_A: /* A-B swapped due to SDL2 layout corresponding to XBox360 */
     cu_ctr_setsnes_single(player, CU_CTR_SNES_B, press);
     ginput_host_set_controller_button(host_slot, CU_CTR_SNES_M_B, press);
     break;
    case SDL_CONTROLLER_BUTTON_BACK:
     cu_ctr_setsnes_single(player, CU_CTR_SNES_SELECT, press);
     ginput_host_set_controller_button(host_slot, CU_CTR_SNES_M_SELECT, press);
     break;
#ifndef HANDHELD_GUIDE_MENU
    case SDL_CONTROLLER_BUTTON_GUIDE:
     cu_ctr_setsnes_single(player, CU_CTR_SNES_SELECT, press);
     ginput_host_set_controller_button(host_slot, CU_CTR_SNES_M_SELECT, press);
     break;
#endif
    case SDL_CONTROLLER_BUTTON_START:
     cu_ctr_setsnes_single(player, CU_CTR_SNES_START, press);
     ginput_host_set_controller_button(host_slot, CU_CTR_SNES_M_START, press);
     break;
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER:
     cu_ctr_setsnes_single(player, CU_CTR_SNES_LSH, press);
     ginput_host_set_controller_button(host_slot, CU_CTR_SNES_M_LSH, press);
     break;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER:
     cu_ctr_setsnes_single(player, CU_CTR_SNES_RSH, press);
     ginput_host_set_controller_button(host_slot, CU_CTR_SNES_M_RSH, press);
     break;
    default:
     break;
   }
  }
 }

 /* Joystick axis input. This complements controller input, necessary due to
 ** the poor API not being able to handle game controllers properly. If SDL2
 ** will be fixed at some point in the future, this may be removed (along with
 ** related patch in ginput_gctr_getplayer()). */

 if ( ((ev->type) == SDL_JOYAXISMOTION) ){ /* ignore P2 input if the keyboard dongle is enabled */

  auint host_slot = ginput_gctr_getslot_from_id(ev->jaxis.which);
  if ((ev->jaxis.axis) == 0U){
   ginput_host_set_controller_dir(host_slot, CU_CTR_SNES_M_LEFT,  ((ev->jaxis.value) <= -16384));
   ginput_host_set_controller_dir(host_slot, CU_CTR_SNES_M_RIGHT, ((ev->jaxis.value) >=  16384));
  }
  if ((ev->jaxis.axis) == 1U){
   ginput_host_set_controller_dir(host_slot, CU_CTR_SNES_M_UP,    ((ev->jaxis.value) <= -16384));
   ginput_host_set_controller_dir(host_slot, CU_CTR_SNES_M_DOWN,  ((ev->jaxis.value) >=  16384));
  }
  player = ginput_gctr_getplayer(ev);
  if (player < 2U && !ginput_mapping_capture && (!ginput_gui_capture_enabled || host_slot != ginput_gui_capture_slot) && (!cu_kbd_get_enabled() || player != 1)) {
   if ((ev->jaxis.axis) == 0U){ /* X axis: Left and Right */
    press = ((ev->jaxis.value) <= -16384);
    ginput_gamectr_dana[player][0] = press;
    ginput_host_set_controller_dir(host_slot, CU_CTR_SNES_M_LEFT, press);
    press = ((ev->jaxis.value) >=  16384);
    ginput_gamectr_dana[player][1] = press;
    ginput_host_set_controller_dir(host_slot, CU_CTR_SNES_M_RIGHT, press);
   }

   if ((ev->jaxis.axis) == 1U){ /* Y axis: Up and Down */
    press = ((ev->jaxis.value) <= -16384);
    ginput_gamectr_dana[player][2] = press;
    ginput_host_set_controller_dir(host_slot, CU_CTR_SNES_M_UP, press);
    press = ((ev->jaxis.value) >=  16384);
    ginput_gamectr_dana[player][3] = press;
    ginput_host_set_controller_dir(host_slot, CU_CTR_SNES_M_DOWN, press);
   }
  }
 }

 /* Mouse axis input. Raw host motion is accumulated for virtual devices. */
 if ((ev->type) == SDL_MOUSEMOTION){
  sint32 mdx = ev->motion.xrel;
  sint32 mdy = ev->motion.yrel;
  uint8 msc = cu_mouse_get_scale();
  ginput_host_mouse_dx += mdx; /* Scaled when consumed */
  ginput_host_mouse_dy += mdy;
  ginput_host_mouse_buttons = ev->motion.state;

  if (cu_mouse_get_enabled()){ /* legacy direct SNES mouse path */
   cu_mouse_set_buttons((uint8)ginput_host_mouse_buttons);
   cu_mouse_set_position(mdx >> msc, mdy >> msc);

   if (guicore_getflags() & 0x0001U){ /* GUICORE_FULLSCREEN HACK TODO */
    SDL_WarpMouseInWindow(guicore_window,400,300); /* keep mouse centered so it doesn't get stuck on the edge of the screen... */
   }
  }
 }else if ((ev->type) == SDL_MOUSEBUTTONDOWN || (ev->type) == SDL_MOUSEBUTTONUP){
  int mx, my;
  (void)my;
  ginput_host_mouse_buttons = SDL_GetMouseState(&mx, &my);
  if (cu_mouse_get_enabled()){
   cu_mouse_set_buttons((uint8)ginput_host_mouse_buttons);
  }
 }


 for (player = 0U; player < 2U; player ++){
  if (player == 0U && cu_mouse_get_enabled()){ continue; }
  if (player == 1U && cu_kbd_get_enabled()){ continue; }
  cu_ctr_setsnes_single(player, CU_CTR_SNES_LEFT,  ginput_gamectr_ddig[player][0] || ginput_gamectr_dana[player][0]);
  cu_ctr_setsnes_single(player, CU_CTR_SNES_RIGHT, ginput_gamectr_ddig[player][1] || ginput_gamectr_dana[player][1]);
  cu_ctr_setsnes_single(player, CU_CTR_SNES_UP,    ginput_gamectr_ddig[player][2] || ginput_gamectr_dana[player][2]);
  cu_ctr_setsnes_single(player, CU_CTR_SNES_DOWN,  ginput_gamectr_ddig[player][3] || ginput_gamectr_dana[player][3]);
 }

#endif

}



boole ginput_host_get_controller_buttons(auint index, auint* buttons)
{
 return ginput_host_get_controller_buttons_ex(index, buttons, ginput_get_controller_options(index));
}

boole ginput_host_get_controller_buttons_ex(auint index, auint* buttons, ginput_controller_options_t options)
{
 if (buttons != NULL){ *buttons = 0U; }
#ifndef USE_SDL1
 if ((buttons == NULL) || (index >= GINPUT_MAX_CONTROLLERS) || (ginput_gamectr[index] == NULL)){
  return FALSE;
 }
 /* Poll the normalized SDL controls: independent digital / analog directions,
 ** plus triggers and stick clicks in the four spare source bits. */
 {
  static SDL_GameControllerButton const source[12] = {
   SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_X, SDL_CONTROLLER_BUTTON_BACK,
   SDL_CONTROLLER_BUTTON_START, SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_DOWN,
   SDL_CONTROLLER_BUTTON_DPAD_LEFT, SDL_CONTROLLER_BUTTON_DPAD_RIGHT,
   SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_Y, SDL_CONTROLLER_BUTTON_LEFTSHOULDER,
   SDL_CONTROLLER_BUTTON_RIGHTSHOULDER
  };
  SDL_GameController* pad = ginput_gamectr[index];
  auint mask = 0U;
  for (auint i = 0U; i < 12U; ++i){ if (SDL_GameControllerGetButton(pad, source[i])){ mask |= 1U << i; } }
#ifndef HANDHELD_GUIDE_MENU
  if (SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_GUIDE)){ mask |= CU_CTR_SNES_M_SELECT; }
#endif
  sint16 x = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX);
  sint16 y = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY);
  sint32 threshold = (sint32)((options.deadzone ? options.deadzone : 50U) * 32768U / 100U);
  if (options.left_stick){
  if (x <= -threshold){ mask |= CU_CTR_SNES_M_LEFT; }
  if (x >= threshold){ mask |= CU_CTR_SNES_M_RIGHT; }
  if (y <= -threshold){ mask |= CU_CTR_SNES_M_UP; }
  if (y >= threshold){ mask |= CU_CTR_SNES_M_DOWN; }
  }
  if (SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) >= 16384){ mask |= 1U << 12; }
  if (SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) >= 16384){ mask |= 1U << 13; }
  if (SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_LEFTSTICK)){ mask |= 1U << 14; }
  if (SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_RIGHTSTICK)){ mask |= 1U << 15; }
  *buttons = mask;
 }
 return TRUE;
#else
 (void)index;
 (void)buttons;
 (void)options;
 return FALSE;
#endif
}

#ifdef HANDHELD_GUIDE_MENU
boole ginput_host_get_controller_guide(auint index)
{
 if ((index >= GINPUT_MAX_CONTROLLERS) || (ginput_gamectr[index] == NULL)){ return FALSE; }
 return SDL_GameControllerGetButton(ginput_gamectr[index], SDL_CONTROLLER_BUTTON_GUIDE) != 0U;
}
#endif

boole ginput_host_get_controller_axis(auint index, auint axis, sint32* value)
{
#ifndef USE_SDL1
 SDL_GameControllerAxis sax = SDL_CONTROLLER_AXIS_LEFTX;
 if ((value == NULL) || (index >= GINPUT_MAX_CONTROLLERS) || (ginput_gamectr[index] == NULL)){
  return FALSE;
 }
 if (axis == 1U){ sax = SDL_CONTROLLER_AXIS_LEFTY; }
 else if (axis != 0U){ return FALSE; }
 *value = (sint32)SDL_GameControllerGetAxis(ginput_gamectr[index], sax);
 return TRUE;
#else
 (void)index;
 (void)axis;
 (void)value;
 return FALSE;
#endif
}

auint ginput_host_get_controller_slot_from_instance(SDL_JoystickID jid)
{
#ifndef USE_SDL1
 return ginput_gctr_getslot_from_id(jid);
#else
 (void)jid;
 return GINPUT_MAX_CONTROLLERS;
#endif
}

void ginput_host_set_gui_capture(boole enable, auint index)
{
#ifndef USE_SDL1
 if ((!enable) || (index >= GINPUT_MAX_CONTROLLERS) || (ginput_gamectr[index] == NULL)){
  if (ginput_gui_capture_enabled){
   ginput_clear_player_controller_state(ginput_gctr_player_from_slot(ginput_gui_capture_slot));
  }
  ginput_gui_capture_enabled = FALSE;
  ginput_gui_capture_slot = 0U;
  return;
 }
 if ((!ginput_gui_capture_enabled) || (ginput_gui_capture_slot != index)){
  if (ginput_gui_capture_enabled){
   ginput_clear_player_controller_state(ginput_gctr_player_from_slot(ginput_gui_capture_slot));
  }
  ginput_clear_player_controller_state(ginput_gctr_player_from_slot(index));
 }
 ginput_gui_capture_enabled = TRUE;
 ginput_gui_capture_slot = index;
#else
 (void)enable;
 (void)index;
#endif
}

boole ginput_host_get_gui_capture(auint* index)
{
#ifndef USE_SDL1
 if (!ginput_gui_capture_enabled){ return FALSE; }
 if (index != NULL){ *index = ginput_gui_capture_slot; }
 return TRUE;
#else
 (void)index;
 return FALSE;
#endif
}

auint ginput_host_get_keyboard_buttons(void)
{
 return ginput_host_kb_buttons;
}

void ginput_host_get_mouse_buttons(auint* buttons)
{
 auint raw = 0U;
 if (ginput_host_mouse_buttons & SDL_BUTTON_LMASK){ raw |= (1U << 0); }
 if (ginput_host_mouse_buttons & SDL_BUTTON_RMASK){ raw |= (1U << 1); }
 if (ginput_host_mouse_buttons & SDL_BUTTON_MMASK){ raw |= (1U << 2); }
#ifdef SDL_BUTTON_X1MASK
 if (ginput_host_mouse_buttons & SDL_BUTTON_X1MASK){ raw |= (1U << 3); }
#endif
#ifdef SDL_BUTTON_X2MASK
 if (ginput_host_mouse_buttons & SDL_BUTTON_X2MASK){ raw |= (1U << 4); }
#endif
 if (buttons != NULL){
  *buttons = raw;
 }
}

void ginput_host_consume_mouse_delta(sint32* dx, sint32* dy)
{
 /* Keep the remainder: shifting each event lost slow motion to the right and
 ** down, but not to the left and up, so the pointer drifted. */
 sint32 div = (sint32)1 << (cu_mouse_get_scale() & 7U);
 sint32 sx = ginput_host_mouse_dx / div;
 sint32 sy = ginput_host_mouse_dy / div;
 if (dx != NULL){ *dx = sx; }
 if (dy != NULL){ *dy = sy; }
 ginput_host_mouse_dx -= sx * div;
 ginput_host_mouse_dy -= sy * div;
}

#ifndef USE_SDL1
typedef enum{
 GINPUT_CURSOR_DEFAULT = 0,
 GINPUT_CURSOR_GUN,
 GINPUT_CURSOR_MOUSE,
 GINPUT_CURSOR_MOUSE_TRAP
}ginput_cursor_mode_t;

static ginput_cursor_mode_t ginput_cursor_mode = GINPUT_CURSOR_DEFAULT;

#if !defined(__EMSCRIPTEN__) && !defined(TARGET_EMSCRIPTEN)
/* 14x14 red crosshair with a 2x2 hole in the middle, hotspot at its centre */
#define GINPUT_GUN_CURSOR_W 14
#define GINPUT_GUN_CURSOR_H 14
static SDL_Cursor* ginput_gun_cursor = NULL;
static boole ginput_gun_cursor_tried = FALSE;

static SDL_Cursor* ginput_get_gun_cursor(void)
{
 static uint32 pix[GINPUT_GUN_CURSOR_W * GINPUT_GUN_CURSOR_H];
 SDL_Surface* surf;
 int x;
 int y;

 if (ginput_gun_cursor_tried){ return ginput_gun_cursor; }
 ginput_gun_cursor_tried = TRUE;
 for (y = 0; y < GINPUT_GUN_CURSOR_H; y++){
  for (x = 0; x < GINPUT_GUN_CURSOR_W; x++){
   boole vert = ((x == 6) || (x == 7)) && (y != 6) && (y != 7);
   boole horz = ((y == 6) || (y == 7)) && (x != 6) && (x != 7);
   pix[(y * GINPUT_GUN_CURSOR_W) + x] = (vert || horz) ? 0xFFFF0000U : 0x00000000U;
  }
 }
 surf = SDL_CreateRGBSurfaceFrom(pix, GINPUT_GUN_CURSOR_W, GINPUT_GUN_CURSOR_H, 32,
                                 GINPUT_GUN_CURSOR_W * 4,
                                 0x00FF0000U, 0x0000FF00U, 0x000000FFU, 0xFF000000U);
 if (surf != NULL){
  ginput_gun_cursor = SDL_CreateColorCursor(surf, (GINPUT_GUN_CURSOR_W / 2) - 1, (GINPUT_GUN_CURSOR_H / 2) - 1);
  SDL_FreeSurface(surf);
 }
 return ginput_gun_cursor; /* NULL if the platform has no color cursors */
}
#endif

/* Light gun or SNES mouse fed by the host mouse on a connected vdev slot */
static void ginput_scan_vdev_pointers(boole* gun, boole* mouse)
{
 auint port;
 auint slot;
 auint b;

 for (port = 0U; port < 2U; port++){
  auint slots = cu_multitap_get_tap_present(port) ? CU_MULTITAP_MAX_SLOTS : 1U;
  for (slot = 0U; slot < slots; slot++){
   cu_vdev_t const* v = cu_vdev_get(cu_multitap_get_slot_vdev(port, slot));
   if ((v == NULL) || (v->type != CU_VDEV_TYPE_SUPERMOUSE32)){ continue; }
   if ((v->options & CU_VDEV_OPT_LIGHT_SENSE) != 0U){ *gun = TRUE; continue; }
   for (b = 0U; b < CU_VDEV_MAX_BINDINGS; b++){
    if ((v->binding[b].type == CU_VDEV_HOST_MOUSE) &&
        ((v->binding[b].flags & CU_VDEV_BIND_AXES) != 0U)){ *mouse = TRUE; }
   }
  }
 }
}
#endif

void ginput_update_host_cursor(boole gui_open)
{
#ifndef USE_SDL1
 ginput_cursor_mode_t mode = GINPUT_CURSOR_DEFAULT;
 boole gun = FALSE;
 boole mouse = FALSE;

 if (!gui_open){
  gun = (cu_gun_any_enabled() != 0U);
  mouse = (cu_mouse_get_enabled() != 0U);
  ginput_scan_vdev_pointers(&gun, &mouse);
  if (gun){
   mode = GINPUT_CURSOR_GUN; /* The gun aims with the absolute pointer */
  }else if (mouse && cu_mouse_get_trap_host_cursor()){
   mode = GINPUT_CURSOR_MOUSE_TRAP;
  }else if (cu_mouse_get_hide_host_cursor()){
   mode = GINPUT_CURSOR_MOUSE;
  }
 }
 if (mode == ginput_cursor_mode){ return; }

#if defined(__EMSCRIPTEN__) || defined(TARGET_EMSCRIPTEN)
 {
  int hide = ((mode == GINPUT_CURSOR_MOUSE) || (mode == GINPUT_CURSOR_MOUSE_TRAP)) ? 1 : 0;
  int crosshair = (mode == GINPUT_CURSOR_GUN) ? 1 : 0;
  (void)SDL_ShowCursor(hide ? SDL_DISABLE : SDL_ENABLE);
  EM_ASM_({
   var c = (typeof Module !== 'undefined' && Module['canvas']) ? Module['canvas'] : document.getElementById('canvas');
   if (c){ c.style.cursor = $0 ? 'none' : ($1 ? 'crosshair' : ''); }
  }, hide, crosshair);
 }
#else
 if (ginput_cursor_mode == GINPUT_CURSOR_MOUSE_TRAP){
  (void)SDL_SetRelativeMouseMode(SDL_FALSE);
 }
 if (mode == GINPUT_CURSOR_GUN){
  SDL_Cursor* cur = ginput_get_gun_cursor();
  SDL_SetCursor((cur != NULL) ? cur : SDL_GetDefaultCursor());
  (void)SDL_ShowCursor(SDL_ENABLE);
 }else{
  SDL_SetCursor(SDL_GetDefaultCursor());
  (void)SDL_ShowCursor((mode == GINPUT_CURSOR_DEFAULT) ? SDL_ENABLE : SDL_DISABLE);
 }
 if (mode == GINPUT_CURSOR_MOUSE_TRAP){
  (void)SDL_SetRelativeMouseMode(SDL_TRUE);
 }
#endif
 ginput_cursor_mode = mode;
#else
 (void)gui_open;
#endif
}

/*
** Sets SNES / UZEM style keymapping (TRUE: UZEM)
*/
void  ginput_setkbuzem(boole kmap)
{
 ginput_kbuzem = kmap;
}



/*
** Retrieves SNES / UZEM style keymapping select (TRUE: UZEM)
*/
boole ginput_iskbuzem(void)
{
 return ginput_kbuzem;
}



/*
** Sets 1 player / 2 players controller allocation (TRUE: 2 players)
*/
void  ginput_set2palloc(boole al2p)
{
#ifndef USE_SDL1
 if (al2p != ginput_2palloc){
  ginput_2palloc = al2p;
  ginput_gctr_printalloc();
 }
#else
 ginput_2palloc = al2p;
#endif
}



/*
** Retrieves 1 player / 2 players controller allocation (TRUE: 2 players)
*/
boole ginput_is2palloc(void)
{
 return ginput_2palloc;
}

/*
** Host controller enumeration for UI / virtual-device binding.
*/
auint ginput_get_controller_slots(void)
{
#ifndef USE_SDL1
 return GINPUT_MAX_CONTROLLERS;
#else
 return 0U;
#endif
}

boole ginput_get_controller_present(auint index)
{
#ifndef USE_SDL1
 if (index >= GINPUT_MAX_CONTROLLERS){ return FALSE; }
 return (ginput_gamectr[index] != NULL) ? TRUE : FALSE;
#else
 (void)index;
 return FALSE;
#endif
}

char const* ginput_get_controller_name(auint index)
{
#ifndef USE_SDL1
#ifndef HEADLESS
 return ginput_gctr_name(index);
#else
 (void)index;
 return "<controller>";
#endif
#else
 (void)index;
 return "<controller>";
#endif
}

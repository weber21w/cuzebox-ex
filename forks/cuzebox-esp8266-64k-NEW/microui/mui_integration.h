#ifndef MUI_INTEGRATION_H
#define MUI_INTEGRATION_H

#include <SDL2/SDL.h>
#include "microui.h"
#include "../types.h"

int   mui_init(void);
void  mui_shutdown(void);
int   mui_handle_event(SDL_Event const* ev);
void  mui_render_overlay(uint32* dest, auint pitch, auint texw, auint texh);
boole mui_is_visible(void);
boole mui_is_open(void);
boole mui_wants_mouse(void);
boole mui_wants_keyboard(void);
boole mui_get_style_snapshot(mu_Style* out);
void  mui_apply_style_snapshot(mu_Style const* in);
#ifdef ENABLE_DEBUGGER
void  mui_debug_value_watches_reset_defaults(void);
boole mui_debug_value_watch_get(auint idx, boole* out_enable, auint* out_region, char* out_addr, auint out_size);
void  mui_debug_value_watch_set(auint idx, boole enable, auint region, char const* addr);
#endif

#endif

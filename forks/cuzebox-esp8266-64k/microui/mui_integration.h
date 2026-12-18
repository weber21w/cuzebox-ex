#ifndef MUI_INTEGRATION_H
#define MUI_INTEGRATION_H

#include <SDL2/SDL.h>
#include "microui.h"
#include "../types.h"

#define MUI_BUF_SIZE 16UL*1024UL

#define MUI_MENU_MAIN	1
#define MUI_MENU_SPIRAM 2

extern mu_Context *muictx;
extern int mui_menus_active;

void mui_draw_rect(mu_Rect rect, mu_Color color);
void mui_draw_text(const char *text, mu_Vec2 pos, mu_Color color);
void mui_draw_icon(int id, mu_Rect rect, mu_Color color);
int mui_get_text_width(const char *text, int len);
int mui_get_text_height(void);
void mui_set_clip_rect(mu_Rect rect);
void mui_clear(mu_Color color);
int mui_init(void);
void mui_process_frame(mu_Context *ctx);
void mui_flush(void);
void mui_render(uint32* dest, auint dpitch);
int mui_sendevent(SDL_Event const* ev);

#endif


#ifndef SDL_H_STUB
#define SDL_H_STUB
#include <stdint.h>
typedef uint8_t Uint8; typedef uint16_t Uint16; typedef uint32_t Uint32; typedef int32_t Sint32; typedef uint64_t Uint64;
typedef struct SDL_Renderer SDL_Renderer; typedef struct SDL_Window SDL_Window; typedef struct SDL_Texture SDL_Texture; typedef struct SDL_Surface SDL_Surface; typedef struct SDL_PixelFormat SDL_PixelFormat; typedef struct SDL_RWops SDL_RWops;
typedef void (*SDL_AudioCallback)(void*, Uint8*, int);
typedef struct SDL_AudioSpec { int freq; Uint16 format; Uint8 channels; Uint8 silence; Uint16 samples; Uint16 padding; Uint32 size; SDL_AudioCallback callback; void* userdata; } SDL_AudioSpec;
typedef struct SDL_Rect { int x,y,w,h; } SDL_Rect;
typedef struct SDL_Color { Uint8 r,g,b,a; } SDL_Color;
typedef struct SDL_Keysym { int sym; } SDL_Keysym;
typedef union SDL_Event { int type; struct { Uint32 type; Uint8 button; Uint8 state; Uint8 clicks; Uint8 padding1; Sint32 x; Sint32 y; } button; struct { Uint32 type; Sint32 x; Sint32 y; Sint32 xrel; Sint32 yrel; } motion; struct { Uint32 type; Sint32 x; Sint32 y; } wheel; struct { Uint32 type; SDL_Keysym keysym; } key; struct { Uint32 type; char text[32]; } text; } SDL_Event;
#define SDL_BUTTON_LEFT 1
#define SDL_INIT_AUDIO 0x10
#define SDL_QUIT 0x100
#define AUDIO_U8 0x0008
#define AUDIO_S16SYS 0x8010
#define SDL_AUDIO_ALLOW_FREQUENCY_CHANGE 0x00000001
#define SDL_AUDIO_ALLOW_FORMAT_CHANGE 0x00000002
#define SDL_AUDIO_ALLOW_CHANNELS_CHANGE 0x00000004
#define SDL_BUTTON_MIDDLE 2
#define SDL_BUTTON_RIGHT 3
#define SDL_WINDOWEVENT 0x200
#define SDL_TEXTINPUT 0x303
#define SDL_KEYDOWN 0x300
#define SDL_KEYUP 0x301
#define SDL_MOUSEWHEEL 0x207
#define SDL_MOUSEMOTION 0x400
#define SDL_MOUSEBUTTONDOWN 0x401
#define SDL_MOUSEBUTTONUP 0x402
#define SDLK_BACKSPACE 8
#define SDLK_F1 282
#define SDLK_F2 283
#define SDLK_F3 284
#define SDLK_F4 285
#define SDLK_F6 287
#define SDLK_F7 288
#define SDLK_F8 289
#define SDLK_F9 290
#define SDLK_F10 291
#define SDLK_F11 292
#define SDLK_F12 293
#define SDLK_RETURN 13
#define SDLK_KP_ENTER 271
#define SDLK_ESCAPE 27
#define SDLK_UP 273
#define SDLK_DOWN 274
#define SDLK_LEFT 276
#define SDLK_RIGHT 275
#define SDLK_PAGEUP 280
#define SDLK_PAGEDOWN 281
#define SDLK_HOME 278
#define SDLK_END 279
#define SDLK_LSHIFT 304
#define SDLK_RSHIFT 303
#define SDLK_LCTRL 306
#define SDLK_RCTRL 305
#define SDLK_LALT 308
#define SDLK_RALT 307
static inline void SDL_StartTextInput(void){}
static inline int SDL_InitSubSystem(Uint32 x){(void)x;return 0;}
static inline Uint32 SDL_OpenAudioDevice(const char*a,int b,const SDL_AudioSpec*c,SDL_AudioSpec*d,int e){(void)a;(void)b;(void)c;(void)d;(void)e;return 1;}
static inline void SDL_CloseAudioDevice(Uint32 x){(void)x;}
static inline void SDL_PauseAudioDevice(Uint32 x,int y){(void)x;(void)y;}
static inline Uint32 SDL_GetTicks(void){return 0;}
static inline void SDL_Delay(Uint32 x){(void)x;}
static inline int SDL_PollEvent(SDL_Event*e){(void)e;return 0;}
static inline const char* SDL_GetAudioDriver(int x){(void)x;return "stub";}
static inline int SDL_GetNumAudioDrivers(void){return 0;}
static inline int SDL_setenv(const char*a,const char*b,int c){(void)a;(void)b;(void)c;return 0;}
#endif

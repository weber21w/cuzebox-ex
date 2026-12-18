#include "SDL.h"
#ifndef SDLK_F5
#define SDLK_F5 286
#endif
SDL_Surface* SDL_CreateRGBSurfaceFrom(void* pixels, int width, int height, int depth, int pitch, unsigned int Rmask, unsigned int Gmask, unsigned int Bmask, unsigned int Amask);
int SDL_SaveBMP(SDL_Surface* surface, const char* file);
void SDL_FreeSurface(SDL_Surface* surface);

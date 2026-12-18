#define VER_DATE 0U
typedef struct SDL_Surface SDL_Surface;
SDL_Surface *SDL_CreateRGBSurfaceFrom(void*,int,int,int,int,unsigned int,unsigned int,unsigned int,unsigned int);
int SDL_SaveBMP(SDL_Surface*, const char*);
void SDL_FreeSurface(SDL_Surface*);

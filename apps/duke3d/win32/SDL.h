/* The few SDL 1.2 calls left in the Duke3D game code (menus: mouse grab), on ps2nt.
   Implemented in dukent.c. */
#ifndef NT_DUKE_SDL_H
#define NT_DUKE_SDL_H
typedef struct SDL_Surface SDL_Surface;
typedef enum { SDL_GRAB_QUERY = -1, SDL_GRAB_OFF = 0, SDL_GRAB_ON = 1 } SDL_GrabMode;
#define SDL_INIT_VIDEO 0x20
SDL_GrabMode SDL_WM_GrabInput(SDL_GrabMode mode);
int SDL_ShowCursor(int toggle);
void SDL_QuitSubSystem(unsigned flags);
void SDL_Quit(void);
#endif

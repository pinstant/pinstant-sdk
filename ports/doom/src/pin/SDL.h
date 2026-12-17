/* SDL.h - the few SDL calls Crispy Doom's core files make, mapped onto the
 * Pinstant platform layer (pin/i_pin.c). Not SDL. Part of the GPL-2.0 Doom
 * engine port (ports/doom). */
#ifndef DOOM_COMPAT_SDL_H
#define DOOM_COMPAT_SDL_H
#include <stdint.h>
#include <stdlib.h>

uint32_t I_PinTicksMs(void);          /* game clock (paused time removed) */
uint64_t I_PinTicksUs(void);
void     I_PinSleepMs(uint32_t ms);

typedef uint8_t  Uint8;
typedef uint16_t Uint16;
typedef uint32_t Uint32;
typedef uint64_t Uint64;
typedef int32_t  Sint32;

#define SDL_INIT_TIMER 0x1u
#define SDL_CONTROLLER_BUTTON_MAX 21
#define SDL_HINT_WINDOWS_DISABLE_THREAD_NAMING "x"
#define SDL_HINT_NO_SIGNAL_HANDLERS "x"
#define SDL_MESSAGEBOX_ERROR 0x10u
#define SDL_VERSION_ATLEAST(x, y, z) 0
#define SDL_MAJOR_VERSION 0
#define SDL_MINOR_VERSION 0
#define SDL_PATCHLEVEL 0

typedef struct { Uint8 major, minor, patch; } SDL_version;
#define SDL_VERSION(v) ((v)->major = 0, (v)->minor = 0, (v)->patch = 0)

static inline Uint32 SDL_GetTicks(void) { return I_PinTicksMs(); }
static inline void SDL_Delay(Uint32 ms) { I_PinSleepMs(ms); }
static inline Uint64 SDL_GetPerformanceCounter(void) { return I_PinTicksUs(); }
static inline Uint64 SDL_GetPerformanceFrequency(void) { return 1000000u; }
static inline int SDL_Init(Uint32 f) { (void)f; return 0; }
static inline void SDL_Quit(void) { }
static inline int SDL_SetHint(const char *a, const char *b) { (void)a; (void)b; return 1; }
static inline void SDL_GetVersion(SDL_version *v) { SDL_VERSION(v); }
static inline const char *SDL_GetPlatform(void) { return "Pinstant"; }
static inline int SDL_ShowSimpleMessageBox(Uint32 f, const char *t, const char *m, void *w)
{ (void)f; (void)t; (void)m; (void)w; return 0; }
#define SDL_qsort qsort
static inline Uint16 SDL_Swap16(Uint16 x) { return (Uint16)(x << 8 | x >> 8); }
static inline Uint32 SDL_Swap32(Uint32 x) { return x >> 24 | (x >> 8 & 0xff00u) | (x << 8 & 0xff0000u) | x << 24; }
#define SDL_SwapLE16(x) (x)
#define SDL_SwapLE32(x) (x)
#define SDL_SwapBE16(x) SDL_Swap16(x)
#define SDL_SwapBE32(x) SDL_Swap32(x)
typedef union SDL_Event { Uint32 type; } SDL_Event;
static inline char *SDL_GetPrefPath(const char *o, const char *a) { (void)o; (void)a; return NULL; }
#define SDL_free free
#endif

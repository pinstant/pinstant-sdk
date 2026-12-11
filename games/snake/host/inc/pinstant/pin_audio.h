/* The PC harness deliberately exercises Snake's pre-rc11 fallback. MIT.
 * Console builds include the actual SDK header and link the real mixer. */
#ifndef HOST_PIN_AUDIO_H
#define HOST_PIN_AUDIO_H
#include <pinstant/pin.h>
#define PIN_AUDIO_HAS() 0
#define PIN_EV_AUDIO_NEED 50
#define PIN_EV_AUDIO_DRAINED 51
typedef int32_t pin_sound_t;
typedef int32_t pin_voice_t;
struct pin_audio_fmt { uint32_t rate; uint16_t channels, format; uint32_t _pad[2]; };
static inline pin_sound_t pin_sound_load(const void *p, uint32_t n, const struct pin_audio_fmt *f)
{ (void)p; (void)n; (void)f; return PIN_E_NOSYS; }
static inline int pin_sound_free(pin_sound_t s) { (void)s; return PIN_E_NOSYS; }
static inline pin_voice_t pin_play(pin_sound_t s, const void *cfg) { (void)s; (void)cfg; return PIN_E_NOSYS; }
static inline pin_voice_t pin_stream_create(const struct pin_audio_fmt *f, uint32_t ms, uint32_t low, uint32_t flags)
{ (void)f; (void)ms; (void)low; (void)flags; return PIN_E_NOSYS; }
static inline int64_t pin_stream_write(pin_voice_t v, const void *p, uint32_t n)
{ (void)v; (void)p; (void)n; return PIN_E_NOSYS; }
static inline int64_t pin_stream_queued(pin_voice_t v) { (void)v; return PIN_E_NOSYS; }
static inline int pin_voice_volume(pin_voice_t v, int32_t vol, uint32_t ms)
{ (void)v; (void)vol; (void)ms; return PIN_E_NOSYS; }
static inline int pin_voice_play(pin_voice_t v) { (void)v; return PIN_E_NOSYS; }
static inline int pin_voice_pause(pin_voice_t v) { (void)v; return PIN_E_NOSYS; }
static inline int pin_voice_resume(pin_voice_t v) { (void)v; return PIN_E_NOSYS; }
static inline int pin_voice_destroy(pin_voice_t v) { (void)v; return PIN_E_NOSYS; }
#endif

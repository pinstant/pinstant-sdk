/* Minimal stand-in for <pinstant/pin.h> so the game builds on a PC for
 * the test harness (host.c). Only what the game uses. MIT. */
#ifndef HOST_PIN_H
#define HOST_PIN_H
#include <stdint.h>
#include <stddef.h>
#define PIN_E_NOSYS (-2)
#define PIN_AUDIO_S16 1
struct pin_audio_config { uint32_t rate, channels, format, buffer_frames; };
struct pin_abi {
    int (*audio_open)(struct pin_audio_config *cfg);
    int (*audio_write)(const void *frames, uint32_t count);
    int (*audio_queued)(void);
    int (*audio_close)(void);
};
const struct pin_abi *pin_abi(void);
struct pin_event { uint16_t type, device, code, mods; int32_t value, value2; uint64_t time_us; };
#define PIN_EV_KEY_DOWN 1
#define PIN_EV_KEY_UP 2
#define PIN_EV_PAD_BUTTON 3
#define PIN_EV_PAD_AXIS 4
#define PIN_EV_QUIT_REQUEST 32
#define PIN_EV_PAUSED 34
#define PIN_EV_RESUMED 35
#define PIN_EV_SUSPENDING 36
enum { PIN_KEY_A = 4, PIN_KEY_D = 7, PIN_KEY_P = 0x13, PIN_KEY_S = 0x16, PIN_KEY_W = 0x1A,
       PIN_KEY_ENTER = 0x28, PIN_KEY_ESCAPE = 0x29, PIN_KEY_BACKSPACE = 0x2A, PIN_KEY_SPACE = 0x2C,
       PIN_KEY_RIGHT = 0x4F, PIN_KEY_LEFT = 0x50, PIN_KEY_DOWN = 0x51, PIN_KEY_UP = 0x52 };
extern void (*pin_input_event_hook)(const struct pin_event *ev);
void pin_input_update(void);
int pin_key_pressed(int k);
int pin_key_down(int k);
int pin_quit_requested(void);
uint64_t pin_time_us(void);
void pin_log(const char *fmt, ...);
int pin_save_write(const char *path, const void *data, size_t len);
int64_t pin_save_read(const char *path, void *buf, size_t cap);
#endif

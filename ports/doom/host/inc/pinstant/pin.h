/* Host (PC) stand-in for libpin, enough for src/i_pin.c. Test harness only.
 * Part of the GPL-2.0 Doom engine port (ports/doom). */
#ifndef HOST_PIN_H
#define HOST_PIN_H
#include <stdint.h>
#include <stddef.h>
#include "../../../../../include/pinstant/pin_abi.h"
const struct pin_abi *pin_abi(void);
extern const struct pin_abi *__pin_abi;
void pin_log(const char *fmt, ...);
void pin_logl(int level, const char *fmt, ...);
void pin_log_str(int level, const char *s);
void pin_exit(int code);
void pin_panic(const char *fmt, ...);
uint64_t pin_time_us(void);
void pin_sleep_us(uint64_t us);
void pin_yield(void);
void pin_cache_clean(const void *a, size_t n);
int  pin_input_poll(struct pin_event *ev);
void pin_input_update(void);
int  pin_key_pressed(int hid);
int  pin_quit_requested(void);
int  pin_key_to_ascii(int hid, int shift);
void *pin_game_load(const char *path, size_t *len);
#define PIN_RGB(r, g, b) (0xFF000000u | ((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))
#define PIN_KEY_ENTER 0x28
#define PIN_KEY_ESCAPE 0x29
struct pin_fb { uint32_t *pixels; int width, height, pitch, filter; };
int  pin_fb_init(struct pin_fb *fb, int w, int h);
void pin_fb_present(struct pin_fb *fb);
void pin_fb_clear(struct pin_fb *fb, uint32_t c);
int  pin_fb_text(struct pin_fb *fb, int x, int y, int s, uint32_t c, const char *t);
void pin_screen_size(int *w, int *h);
void pin_player_update(void);
int  pin_player_get(int player, struct pin_player_state *out);
int  pin_player_pad_pressed(int player, int button);
int  pin_player_mouse_down(int player, int button);
int64_t pin_player_mouse_dx(int player);
int64_t pin_player_mouse_dy(int player);
#endif

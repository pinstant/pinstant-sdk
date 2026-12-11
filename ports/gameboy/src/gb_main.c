#include "../../common/stream_output.h"
/*
 * gb_main.c - the Pinstant front end of the Game Boy engine: pin_main,
 * loading the cartridge of the launched game (PLATFORM_PLAN.md 6d), the
 * SameBoy core (DMG and Game Boy Color), keyboard (and, when the ABI has
 * them, gamepad) input, the picture, sound, battery saves with the MBC3
 * real-time clock, save states and the overlay tab.
 *
 * Picture: the LCD is 160x144 square pixels. It is shown at the largest
 * whole multiple that fits (7x = 1120x1008 on a 1080p screen), centred,
 * nearest-neighbour (sharp). As in the Atari 2600 engine the CPU expands it
 * into a screen-sized buffer (only the lines that changed since that buffer
 * was last shown), because the v1 kernel stretches the first plane over the
 * whole screen and ignores dst rect / filter; GB_SCALE_HVS=1 instead hands
 * the 160x144 frame to the HVS with a destination rectangle and
 * PIN_FILTER_NEAREST.
 *
 * Timing: the Game Boy makes 59.73 frames a second; one frame runs per 60 Hz
 * vblank (0.46% fast, not noticeable, no judder). The core's sample rate is
 * set so that its sound comes out at the kernel's rate in real time, trimmed
 * by +-0.5% to keep the audio queue near 50 ms.
 *
 * Copyright (c) 2026 The Pinstant authors. Expat (MIT) licence, like the
 * SameBoy core it drives (see ../LICENSE and ../sameboy/LICENSE-SameBoy.txt).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pinstant/pin.h>
#include <pinstant/pin_engine.h>

#include "gb.h"
#include "bootroms.h"

#ifndef GB_SCALE_HVS
#define GB_SCALE_HVS 0
#endif

#define LCD_W 160
#define LCD_H 144

static GB_gameboy_t *gb;
static uint32_t pixels[LCD_W * LCD_H];

/* ------------------------------------------------------------ settings
 * Per game, in the game's save folder. */
#define SET_MAGIC 0x31534247u   /* "GBS1" */
enum { HW_AUTO, HW_DMG, HW_CGB };
enum { PAL_GREEN, PAL_GREY, PAL_POCKET, PAL_LIGHT, PAL_COUNT };
struct gb_settings {
    uint32_t magic, version;
    uint8_t hw, palette, _pad[6];
};
static struct gb_settings set = { SET_MAGIC, 1, HW_AUTO, PAL_GREEN, {0} };
static int set_dirty;

static void settings_load(void)
{
    struct gb_settings s;
    if (pin_save_read("gb.cfg", &s, sizeof s) == (int64_t)sizeof s && s.magic == SET_MAGIC && s.version == 1) {
        set = s;
        if (set.hw > HW_CGB) set.hw = HW_AUTO;
        if (set.palette >= PAL_COUNT) set.palette = PAL_GREEN;
    }
}
static void settings_save(void)
{
    if (!set_dirty) return;
    if (pin_save_write("gb.cfg", &set, sizeof set) == 0) set_dirty = 0;
}

static const GB_palette_t *palette_of(int p)
{
    switch (p) {
    case PAL_GREY:   return &GB_PALETTE_GREY;
    case PAL_POCKET: return &GB_PALETTE_MGB;
    case PAL_LIGHT:  return &GB_PALETTE_GBL;
    default:         return &GB_PALETTE_DMG;
    }
}

/* ------------------------------------------------------------ cartridge */
static uint8_t *rom;
static size_t rom_len;
static int cgb_flag;                             /* header 0x143: 0x80 = CGB enhanced, 0xC0 = CGB only */

static GB_model_t model_for_settings(void)
{
    if (cgb_flag == 0xC0) return GB_MODEL_CGB_E;   /* Game Boy Color only */
    if (set.hw == HW_CGB) return GB_MODEL_CGB_E;
    if (set.hw == HW_DMG) return GB_MODEL_DMG_B;
    return (cgb_flag & 0x80) ? GB_MODEL_CGB_E : GB_MODEL_DMG_B;
}

static void boot_rom_cb(GB_gameboy_t *g, GB_boot_rom_t type)
{
    /* SameBoy's own open-source boot ROMs (not Nintendo's) */
    if (type >= GB_BOOT_ROM_CGB_0) GB_load_boot_rom_from_buffer(g, cgb_boot, sizeof cgb_boot);
    else GB_load_boot_rom_from_buffer(g, dmg_boot, sizeof dmg_boot);
}

static uint32_t rgb_encode(GB_gameboy_t *g, uint8_t r, uint8_t gg, uint8_t b)
{
    (void)g;
    return 0xFF000000u | ((uint32_t)r << 16) | ((uint32_t)gg << 8) | b;
}

static int frame_ready;
static void vblank_cb(GB_gameboy_t *g, GB_vblank_type_t type) { (void)g; (void)type; frame_ready = 1; }

static void log_cb(GB_gameboy_t *g, const char *s, GB_log_attributes_t a)
{
    (void)g; (void)a;
    char b[200];
    size_t n = strlen(s);
    if (n >= sizeof b) n = sizeof b - 1;
    memcpy(b, s, n); b[n] = 0;
    while (n && (b[n - 1] == '\n' || b[n - 1] == '\r')) b[--n] = 0;
    if (n) pin_log("gb core: %s", b);
}

/* ------------------------------------------------------------ battery (cartridge RAM + RTC) */
static uint8_t *bat_buf;
static int bat_size;

static void battery_load(void)
{
    bat_size = GB_save_battery_size(gb);
    if (bat_size <= 0) return;
    bat_buf = malloc((size_t)bat_size);
    if (!bat_buf) { bat_size = 0; return; }
    int64_t n = pin_save_read("battery.sav", bat_buf, (size_t)bat_size);
    if (n > 0) {
        GB_load_battery_from_buffer(gb, bat_buf, (size_t)n);
        pin_log("gb: battery save loaded (%d bytes)", (int)n);
    }
    GB_clear_battery_dirty(gb);
}

static void battery_save(int force)
{
    if (bat_size <= 0 || (!force && !GB_get_battery_dirty(gb))) return;
    int n = GB_save_battery_to_buffer(gb, bat_buf, (size_t)bat_size);
    if (n > 0 && pin_save_write("battery.sav", bat_buf, (size_t)n) == 0) GB_clear_battery_dirty(gb);
}

/* ------------------------------------------------------------ video */
static int scr_w = 1920, scr_h = 1080;
static int scale, dst_x, dst_y, dst_w, dst_h;
static struct pin_bo bo[2];
static int buf_w, buf_h, buf_pitch, cur;
#if !GB_SCALE_HVS
static uint32_t shown[2][LCD_H][LCD_W];
static uint8_t shown_valid[2][LCD_H];
#endif

static void video_init(void)
{
    pin_screen_size(&scr_w, &scr_h);
    if (scr_w <= 0 || scr_h <= 0 || scr_w > 4096) { scr_w = 1920; scr_h = 1080; }
    scale = scr_h / LCD_H;
    if (scr_w / LCD_W < scale) scale = scr_w / LCD_W;
    if (scale < 1) scale = 1;
    dst_w = LCD_W * scale; dst_h = LCD_H * scale;
    dst_x = (scr_w - dst_w) / 2; dst_y = (scr_h - dst_h) / 2;
#if GB_SCALE_HVS
    buf_w = LCD_W; buf_h = LCD_H;
#else
    buf_w = scr_w; buf_h = scr_h;
#endif
    buf_pitch = (buf_w + 3) & ~3;
    for (int i = 0; i < 2; i++) {
        int r = pin_abi()->gpu_bo_create((uint64_t)buf_pitch * buf_h * 4, PIN_BO_SCANOUT | PIN_BO_CACHED, &bo[i]);
        if (r < 0) pin_panic("gb: no scanout buffer (%d)", r);
        memset(bo[i].map, 0, (size_t)buf_pitch * buf_h * 4);
        pin_cache_clean(bo[i].map, (size_t)bo[i].size);
    }
    pin_log("gb: 160x144 x%d -> %dx%d at %d,%d (%s)", scale, dst_w, dst_h, dst_x, dst_y,
            GB_SCALE_HVS ? "HVS nearest" : "CPU nearest");
}

static void present(void)
{
    struct pin_bo *b = &bo[cur];
    uint32_t *base = (uint32_t *)b->map;
    struct pin_plane p;
    memset(&p, 0, sizeof p);
#if GB_SCALE_HVS
    for (int y = 0; y < LCD_H; y++) memcpy(base + (size_t)y * buf_pitch, pixels + y * LCD_W, LCD_W * 4);
    pin_cache_clean(base, (size_t)buf_pitch * LCD_H * 4);
    p.src_w = LCD_W; p.src_h = LCD_H;
    p.dst_x = dst_x; p.dst_y = dst_y; p.dst_w = (uint32_t)dst_w; p.dst_h = (uint32_t)dst_h;
#else
    for (int y = 0; y < LCD_H; y++) {
        const uint32_t *s = pixels + y * LCD_W;
        if (shown_valid[cur][y] && !memcmp(shown[cur][y], s, LCD_W * 4)) continue;
        memcpy(shown[cur][y], s, LCD_W * 4);
        shown_valid[cur][y] = 1;
        uint32_t *d0 = base + (size_t)(dst_y + y * scale) * buf_pitch + dst_x;
        uint32_t *d = d0;
        for (int x = 0; x < LCD_W; x++) {
            uint32_t c = s[x];
            for (int k = 0; k < scale; k++) *d++ = c;
        }
        for (int r = 1; r < scale; r++) memcpy(d0 + (size_t)r * buf_pitch, d0, (size_t)dst_w * 4);
        pin_cache_clean(d0, ((size_t)(scale - 1) * buf_pitch + dst_w) * 4);
    }
    p.src_w = (uint32_t)buf_w; p.src_h = (uint32_t)buf_h;
#endif
    p.bo_handle = b->handle;
    p.format = PIN_FMT_XRGB8888;
    p.pitch = (uint32_t)buf_pitch * 4;
    p.alpha = 255;
    p.filter = PIN_FILTER_NEAREST;
    pin_abi()->display_commit(&p, 1, PIN_COMMIT_WAIT);
    cur ^= 1;
}

/* Thumbnail for save states: 200x180 (x1.25, nearest). */
#define THUMB_W 200
#define THUMB_H 180
static uint32_t thumb[THUMB_W * THUMB_H];
static void make_thumb(void)
{
    for (int y = 0; y < THUMB_H; y++)
        for (int x = 0; x < THUMB_W; x++)
            thumb[y * THUMB_W + x] = pixels[(y * LCD_H / THUMB_H) * LCD_W + x * LCD_W / THUMB_W];
}

/* ------------------------------------------------------------ audio */
static int audio_ok;
static uint32_t audio_rate = 48000;
static struct port_stream output = { .voice = PIN_E_NOSYS };
static int trim = 0;                              /* -1, 0, +1: core rate 0.5% lower / nominal / higher */

static void sample_cb(GB_gameboy_t *g, GB_sample_t *s)
{
    (void)g;
    if (!audio_ok) return;
    const int16_t frame[2] = { s->left, s->right };
    if (port_stream_append(&output, frame, 1) != 1) {
        port_stream_close(&output); audio_ok = 0;
        pin_log("gb: audio stopped: prolonged output backpressure");
    }
}

static void audio_rate_apply(void)
{
    /* one 59.73 Hz Game Boy frame per 60 Hz vblank: make the core produce
     * audio_rate samples per real second */
    double r = audio_rate * (4194304.0 / 70224.0) / 60.0;
    if (trim > 0) r *= 1.005;
    else if (trim < 0) r *= 0.995;
    GB_set_sample_rate(gb, (unsigned)(r + 0.5));
}

static void audio_init(void)
{
    if (!port_stream_open(&output, 48000)) {
        pin_log("gb: no stream audio (%d), running silent", output.voice);
        GB_set_sample_rate(gb, 0);
        return;
    }
    audio_rate = 48000;
    audio_ok = 1;
    GB_apu_set_sample_callback(gb, sample_cb);
    GB_set_highpass_filter_mode(gb, GB_HIGHPASS_ACCURATE);
    audio_rate_apply();
    pin_log("gb: audio %u Hz, %u ch", audio_rate, 2u);
}

static void audio_flush(void)
{
    if (!audio_ok) return;
    if (!port_stream_flush(&output)) { audio_ok = 0; return; }
    int q = port_stream_queued(&output);
    if (q < 0) { audio_ok = 0; return; }
    int target = (int)(audio_rate / 20);          /* 50 ms */
    int t = q > target + target / 2 ? -1 : (q >= 0 && q < target / 2) ? 1 : 0;
    if (t != trim) { trim = t; audio_rate_apply(); }
}

/* ------------------------------------------------------------ input
 *   d-pad: arrows            A: X / Space / L         B: Z / Left Ctrl / K
 *   Start: Enter             Select: Tab / Backspace / Right Shift
 *   F1: reset   F6 / F7: save / load slot 1 (the overlay has 4 slots) */
static int pad_btn[8];                           /* GB_key_t order, from gamepads */
static int reset_req;

static void map_keys(void)
{
    int k[8];
    k[GB_KEY_RIGHT]  = pin_key_down(PIN_KEY_RIGHT);
    k[GB_KEY_LEFT]   = pin_key_down(PIN_KEY_LEFT);
    k[GB_KEY_UP]     = pin_key_down(PIN_KEY_UP);
    k[GB_KEY_DOWN]   = pin_key_down(PIN_KEY_DOWN);
    k[GB_KEY_A]      = pin_key_down(PIN_KEY_X) || pin_key_down(PIN_KEY_SPACE) || pin_key_down(PIN_KEY_L);
    k[GB_KEY_B]      = pin_key_down(PIN_KEY_Z) || pin_key_down(PIN_KEY_LEFTCTRL) || pin_key_down(PIN_KEY_K);
    k[GB_KEY_SELECT] = pin_key_down(PIN_KEY_TAB) || pin_key_down(PIN_KEY_BACKSPACE) || pin_key_down(PIN_KEY_RIGHTSHIFT);
    k[GB_KEY_START]  = pin_key_down(PIN_KEY_ENTER);
    for (int i = 0; i < 8; i++) GB_set_key_state(gb, (GB_key_t)i, k[i] || pad_btn[i]);
    if (pin_key_pressed(PIN_KEY_F1)) reset_req = 1;
}

/* Gamepads: PIN_EV_PAD_* are "(later)" in ABI 1.0-rc3; used once pin_abi.h
 * defines the button codes (🟥F). D-pad or left stick = d-pad, A/B = A/B,
 * Start = Start, Back = Select. */
static void on_event(const struct pin_event *ev)
{
    if (ev->type == PIN_EV_PAD_AXIS) {
        int v = ev->value;
        if ((ev->code & 1) == 0) { pad_btn[GB_KEY_LEFT] = v < -16000; pad_btn[GB_KEY_RIGHT] = v > 16000; }
        else { pad_btn[GB_KEY_UP] = v < -16000; pad_btn[GB_KEY_DOWN] = v > 16000; }
    } else if (ev->type == PIN_EV_PAD_BUTTON) {
#ifdef PIN_PAD_A
        int c = ev->code, on = ev->value != 0;
        if (c == PIN_PAD_A) pad_btn[GB_KEY_A] = on;
        else if (c == PIN_PAD_B) pad_btn[GB_KEY_B] = on;
#ifdef PIN_PAD_START
        else if (c == PIN_PAD_START) pad_btn[GB_KEY_START] = on;
#endif
#ifdef PIN_PAD_BACK
        else if (c == PIN_PAD_BACK) pad_btn[GB_KEY_SELECT] = on;
#endif
#ifdef PIN_PAD_DPAD_UP
        else if (c == PIN_PAD_DPAD_UP) pad_btn[GB_KEY_UP] = on;
        else if (c == PIN_PAD_DPAD_DOWN) pad_btn[GB_KEY_DOWN] = on;
        else if (c == PIN_PAD_DPAD_LEFT) pad_btn[GB_KEY_LEFT] = on;
        else if (c == PIN_PAD_DPAD_RIGHT) pad_btn[GB_KEY_RIGHT] = on;
#endif
#else
        pad_btn[(ev->code & 1) ? GB_KEY_B : GB_KEY_A] = ev->value != 0;
#endif
    }
}

/* ------------------------------------------------------------ save states */
#define NSLOTS 4
static char slots_text[NSLOTS * 24];
static uint8_t *state_buf;
static size_t state_cap;

enum { IT_SLOTS = 1, IT_HDR, IT_RESET, IT_HW, IT_PAL, IT_HELP };
static struct pin_overlay_item items[] = {
    { .id = IT_SLOTS, .kind = PIN_OVI_SLOTS, .max = NSLOTS, .label = "Save states", .text = slots_text },
    { .id = IT_HDR, .kind = PIN_OVI_HEADER, .label = "Console" },
    { .id = IT_RESET, .kind = PIN_OVI_BUTTON, .flags = PIN_OVF_RESUMES, .label = "Reset", .text = "F1" },
    { .id = IT_HW, .kind = PIN_OVI_CHOICE, .label = "Hardware (resets)", .text = "Automatic\nGame Boy\nGame Boy Color" },
    { .id = IT_PAL, .kind = PIN_OVI_CHOICE, .label = "Game Boy screen", .text = "Green\nGrey\nPocket\nLight" },
    { .id = IT_HELP, .kind = PIN_OVI_INFO, .label = "Keys",
      .text = "Arrows: d-pad; X/Space: A; Z/Ctrl: B; Enter: Start; Tab: Select" },
};
#define NITEMS (sizeof items / sizeof items[0])
static int overlay_ok;

static void slots_refresh(void)
{
    char *p = slots_text;
    for (int i = 0; i < NSLOTS; i++)
        p += sprintf(p, "%s%s", i ? "\n" : "", pin_state_exists(i) ? "Saved" : "");
}

static int state_save(int slot)
{
    size_t need = GB_get_save_state_size(gb);
    if (need > state_cap) { free(state_buf); state_buf = malloc(need); state_cap = state_buf ? need : 0; }
    if (!state_buf) return -1;
    GB_save_state_to_buffer(gb, state_buf);
    make_thumb();
    int r = pin_state_write(slot, state_buf, need, thumb, THUMB_W, THUMB_H);
    pin_log("gb: state %d saved (%u bytes): %d", slot, (unsigned)need, r);
    slots_refresh();
    if (overlay_ok) { pin_overlay_update(&items[0]); pin_state_show_thumb(IT_SLOTS, slot); }
    return r;
}

static int state_load(int slot)
{
    size_t len;
    void *d = pin_state_load(slot, &len);
    if (!d) return -1;
    int r = GB_load_state_from_buffer(gb, d, len);
    free(d);
    pin_log("gb: state %d load: %d", slot, r);
    return r;
}

static void apply_palette(void) { GB_set_palette(gb, palette_of(set.palette)); }

static void hard_reset(void)
{
    battery_save(0);
    GB_model_t m = model_for_settings();
    if (m != GB_get_model(gb)) GB_switch_model_and_reset(gb, m);
    else GB_reset(gb);
    apply_palette();
    pin_log("gb: reset (%s)", GB_is_cgb(gb) ? "Game Boy Color" : "Game Boy");
}

static void overlay_init(const char *title)
{
    slots_refresh();
    items[3].value = set.hw; items[4].value = set.palette;
    overlay_ok = pin_overlay_set(title, items, NITEMS) >= 0;
    if (!overlay_ok) { pin_log("gb: no overlay tab on this kernel"); return; }
    for (int i = 0; i < NSLOTS; i++) if (pin_state_exists(i)) pin_state_show_thumb(IT_SLOTS, i);
}

static void overlay_events(void)
{
    struct pin_event ev;
    while (pin_overlay_next(&ev)) {
        if (ev.type == PIN_EV_OVERLAY_ACTIVATE) {
            if (ev.code == IT_SLOTS) {
                if (ev.value2 == PIN_OVSLOT_SAVE) state_save(ev.value);
                else if (ev.value2 == PIN_OVSLOT_LOAD) state_load(ev.value);
                else if (ev.value2 == PIN_OVSLOT_DELETE) {
                    pin_state_delete(ev.value);
                    pin_abi()->overlay_slot_image(IT_SLOTS, (uint32_t)ev.value, NULL, 0, 0, 0);
                    slots_refresh();
                    pin_overlay_update(&items[0]);
                }
            } else if (ev.code == IT_RESET) reset_req = 1;
        } else if (ev.type == PIN_EV_OVERLAY_CHANGE) {
            if (ev.code == IT_HW && ev.value >= 0 && ev.value <= HW_CGB) {
                set.hw = (uint8_t)ev.value; set_dirty = 1;
                if (model_for_settings() != GB_get_model(gb)) reset_req = 1;
            } else if (ev.code == IT_PAL && ev.value >= 0 && ev.value < PAL_COUNT) {
                set.palette = (uint8_t)ev.value; set_dirty = 1;
                apply_palette();
            }
        }
    }
}

/* ------------------------------------------------------------ lifecycle */
static volatile int want_flush;
static void (*prev_hook)(const struct pin_event *);
static void lifecycle_hook(const struct pin_event *ev)
{
    if (ev->type == PIN_EV_SUSPENDING || ev->type == PIN_EV_QUIT_REQUEST) want_flush = 1;
    on_event(ev);
    if (prev_hook) prev_hook(ev);
}

/* ------------------------------------------------------------ no game */
static int about_screen(void)
{
    struct pin_fb fb;
    if (pin_fb_init(&fb, 640, 360) < 0) return 0;
    while (!pin_quit_requested()) {
        pin_input_update();
        if (pin_key_pressed(PIN_KEY_ESCAPE) || pin_key_pressed(PIN_KEY_ENTER)) break;
        pin_fb_clear(&fb, PIN_RGB(20, 28, 20));
        pin_fb_text(&fb, 40, 60, 3, PIN_RGB(200, 230, 150), "Game Boy engine");
        pin_fb_text(&fb, 40, 130, 1, PIN_RGB(220, 220, 220), "Start a Game Boy or Game Boy Color game from the dashboard.");
        pin_fb_text(&fb, 40, 160, 1, PIN_RGB(160, 160, 160), "Based on the SameBoy core by Lior Halphon (Expat licence).");
        pin_fb_text(&fb, 40, 300, 1, PIN_RGB(160, 160, 160), "Enter / Esc: back");
        pin_fb_present(&fb);
    }
    pin_fb_free(&fb);
    return 0;
}

int pin_main(int argc, char **argv)
{
    (void)argc; (void)argv;
    const char *rom_path = NULL;
    if (pin_engine_launch() && pin_engine_content_count() > 0) rom_path = pin_engine_content(0);
    if (!rom_path) return about_screen();

    rom = pin_game_load(rom_path, &rom_len);
    if (!rom) pin_panic("gb: cannot read %s", rom_path);
    if (rom_len < 0x150) pin_panic("gb: %s: not a Game Boy cartridge (%u bytes)", rom_path, (unsigned)rom_len);
    cgb_flag = rom[0x143] & 0xC0;

    settings_load();
    gb = GB_init(GB_alloc(), model_for_settings());
    GB_set_log_callback(gb, log_cb);
    GB_set_boot_rom_load_callback(gb, boot_rom_cb);
    GB_set_pixels_output(gb, pixels);
    GB_set_rgb_encode_callback(gb, rgb_encode);
    GB_set_vblank_callback(gb, vblank_cb);
    GB_set_border_mode(gb, GB_BORDER_NEVER);
    GB_set_color_correction_mode(gb, GB_COLOR_CORRECTION_MODERN_BALANCED);
    GB_set_rtc_mode(gb, GB_RTC_MODE_SYNC_TO_HOST);
    apply_palette();
    boot_rom_cb(gb, GB_is_cgb(gb) ? GB_BOOT_ROM_CGB : GB_BOOT_ROM_DMG);
    GB_load_rom_from_buffer(gb, rom, rom_len);
    battery_load();
    GB_reset(gb);
    apply_palette();
    char hdr_title[17] = {0};
    GB_get_rom_title(gb, hdr_title);
    pin_log("gb: %s, %u bytes, \"%s\", crc %08x, %s, battery %d bytes", rom_path, (unsigned)rom_len, hdr_title,
            GB_get_rom_crc32(gb), GB_is_cgb(gb) ? "Game Boy Color" : "Game Boy", bat_size);

    video_init();
    audio_init();
    char title[64];
    if (pin_engine_manifest_str("title", title, sizeof title) <= 0) snprintf(title, sizeof title, "Game Boy");
    overlay_init(title);
    prev_hook = pin_input_event_hook;
    pin_input_event_hook = lifecycle_hook;

    unsigned frames = 0;
    while (!pin_quit_requested()) {
        pin_input_update();
        overlay_events();
        if (want_flush) { battery_save(0); settings_save(); want_flush = 0; }
        if (pin_paused()) { present(); continue; }   /* blocks until resumed or an overlay event */
        map_keys();
        if (reset_req) { reset_req = 0; hard_reset(); }
        if (pin_key_pressed(PIN_KEY_F6)) state_save(0);
        if (pin_key_pressed(PIN_KEY_F7)) state_load(0);
        frame_ready = 0;
        for (int guard = 0; !frame_ready && guard < 4; guard++) GB_run_frame(gb);
        audio_flush();
        present();
        if (++frames % 120 == 0) { battery_save(0); settings_save(); }
    }
    battery_save(0);
    settings_save();
    port_stream_close(&output);
    return 0;
}

/* the current LCD picture (XRGB), for the PC test harness */
const uint32_t *gbe_pixels(void) { return pixels; }

/* Native Doom DMX effects on OS sound/voice handles.
 * Copyright (C) 2026 The Pinstant authors. GPL-2.0-or-later. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pinstant/pin_audio.h>
#include "i_sound.h"
#include "w_wad.h"
#include "z_zone.h"
#include "d_mode.h"

#define CHANNELS 32
#define CACHE_LIMIT 256
struct sample { int lump; pin_sound_t sound; struct sample *next; };
static struct sample *cache;
static unsigned cached;
static pin_voice_t voices[CHANNELS];
static int initialized, prefix;
static int reported;
static unsigned le16(const byte *p) { return p[0] | (unsigned)p[1] << 8; }
static uint32_t le32(const byte *p) { return le16(p) | (uint32_t)le16(p + 2) << 16; }
static int volume(int v) { return v < 0 ? 0 : v > 127 ? 127 : v; }
static int pan(int sep) { if (sep < 0) sep = 0; if (sep > 254) sep = 254; return (sep - 127) * (sep < 127 ? 32768 : 32767) / 127; }
static void stop(int channel)
{
    if (channel < 0 || channel >= CHANNELS) return;
    if (voices[channel] >= 0) pin_voice_destroy(voices[channel]);
    voices[channel] = PIN_E_NOENT;
}
static void shutdown(void)
{
    if (!initialized) return;
    for (int i = 0; i < CHANNELS; i++) stop(i);
    while (cache) { struct sample *next = cache->next; pin_sound_free(cache->sound); free(cache); cache = next; }
    cached = 0; initialized = 0; reported = 0;
}
static boolean init(GameMission_t mission)
{
    shutdown(); prefix = mission == doom || mission == pack_chex || mission == pack_hacx
        || mission == doom2 || mission == pack_tnt || mission == pack_plut;   /* DS* lumps */
    for (int i = 0; i < CHANNELS; i++) voices[i] = PIN_E_NOENT;
    initialized = 1;
    return true; /* An unavailable output is reported by the first load/play. */
}
static int lump_num(sfxinfo_t *info)
{
    char name[12];
    if (!info) return -1;
    if (info->link) info = info->link;
    snprintf(name, sizeof name, "%s%.8s", prefix ? "ds" : "", info->name);
    return W_CheckNumForName(name);
}
static pin_sound_t load(int lump)
{
    for (struct sample *s = cache; s; s = s->next) if (s->lump == lump) return s->sound;
    if (lump < 0 || cached >= CACHE_LIMIT) return PIN_E_NOENT;
    int bytes = W_LumpLength(lump);
    if (bytes < 8 || bytes > 16 * 1024 * 1024) return PIN_E_INVAL;
    const byte *data = W_CacheLumpNum(lump, PU_STATIC);
    unsigned rate = le16(data + 2); uint32_t count = le32(data + 4);
    /* DMX's 16 padding samples at either end are not audible content. */
    if (le16(data) != 3 || rate < 4000 || count <= 48 || count > (uint32_t)bytes - 8) {
        W_ReleaseLumpNum(lump); return PIN_E_INVAL;
    }
    const struct pin_audio_fmt fmt = { .rate = rate, .channels = 1, .format = PIN_AUDIO_U8 };
    pin_sound_t sound = pin_sound_load(data + 24, count - 32, &fmt);
    W_ReleaseLumpNum(lump);
    if (sound < 0) return sound;
    struct sample *s = malloc(sizeof *s);
    if (!s) { pin_sound_free(sound); return PIN_E_NOMEM; }
    s->lump = lump; s->sound = sound; s->next = cache; cache = s; cached++;
    return sound;
}
static void params(int channel, int vol, int sep)
{
    if (channel < 0 || channel >= CHANNELS || voices[channel] < 0) return;
    pin_voice_volume(voices[channel], volume(vol) * 65536 / 127, 0);
    pin_voice_pan(voices[channel], pan(sep));
}
static int start(sfxinfo_t *info, int channel, int vol, int sep, int pitch)
{
    if (!initialized || !info || channel < 0 || channel >= CHANNELS) return -1;
    stop(channel);
    pin_sound_t sound = load(lump_num(info));
    if (sound < 0) { if (!reported) { pin_log("doom: sound effect unavailable (%d)", sound); reported = 1; } return -1; }
    struct pin_voice_cfg cfg = { .size = sizeof cfg, .flags = PIN_VOICE_HQ | PIN_VOICE_GROUP_SFX,
        .volume = volume(vol) ? volume(vol) * 65536 / 127 : 1, .pan = pan(sep) };
    if (info->link && info->pitch > 0) cfg.pitch = (unsigned)info->pitch * 65536 / 128;
    else if (pitch > 0 && pitch != NORM_PITCH) cfg.pitch = (unsigned)pitch * 65536 / NORM_PITCH;   /* Crispy's pitch shift */
    voices[channel] = pin_play(sound, &cfg);
    if (voices[channel] < 0) return -1;
    if (!volume(vol)) pin_voice_volume(voices[channel], 0, 0); /* cfg0 means default unity */
    return channel;
}
static boolean playing(int channel)
{
    if (channel < 0 || channel >= CHANNELS || voices[channel] < 0) return false;
    struct pin_voice_state state;
    if (pin_voice_state(voices[channel], &state) || state.state == PIN_VSTATE_STOPPED || state.state == PIN_VSTATE_DRAINED) {
        stop(channel); return false;
    }
    return true;
}
static void update(void) { for (int i = 0; i < CHANNELS; i++) if (voices[i] >= 0) playing(i); }
static const snddevice_t devices[] = { SNDDEVICE_SB, SNDDEVICE_ADLIB, SNDDEVICE_GENMIDI };
const sound_module_t DG_sound_module = { devices, arrlen(devices), init, shutdown, lump_num,
    update, params, start, stop, playing, NULL };

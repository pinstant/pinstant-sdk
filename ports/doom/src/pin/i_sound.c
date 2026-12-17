/*
 * i_sound.c - Crispy Doom's sound/music interface (i_sound.h) on Pinstant:
 * effects through the native OS voices (i_pin_sound.c), music through the
 * WAD's GENMIDI instruments on emulated OPL3 (opl/i_oplmusic.c). No SDL.
 *
 * Based on Chocolate/Crispy Doom's i_sound.c, (C) 2005-2014 Simon Howard,
 * GPL-2.0-or-later. Copyright (C) 2026 The Pinstant authors. Part of the
 * GPL-2.0 Doom engine port (ports/doom).
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "doomtype.h"
#include "i_sound.h"
#include "i_video.h"
#include "m_argv.h"
#include "m_config.h"

extern const sound_module_t DG_sound_module;   /* i_pin_sound.c */
extern const music_module_t music_opl_module;  /* opl/i_oplmusic.c */

int snd_samplerate = 44100;
int snd_cachesize = 64 * 1024 * 1024;
int snd_maxslicetime_ms = 28;
char *snd_musiccmd = "";
int snd_pitchshift = -1;
int use_libsamplerate = 0;
float libsamplerate_scale = 0.65f;
char *music_pack_path = "";
char *timidity_cfg_path = "";
char *gus_patch_path = "";
int gus_ram_kb = 1024;
int snd_musicdevice = SNDDEVICE_SB;
int snd_sfxdevice = SNDDEVICE_SB;

/* DOS-only options, kept so the config file round-trips */
static int snd_sbport = 0, snd_sbirq = 0, snd_sbdma = 0, snd_mport = 0;

static const sound_module_t *sound_module;
static const music_module_t *music_module;

boolean IsMus(byte *mem, int len) { return len > 4 && !memcmp(mem, "MUS\x1a", 4); }

void I_InitSound(GameMission_t mission)
{
    if (M_CheckParm("-nosound") > 0 || screensaver_mode) return;
    if (!M_CheckParm("-nosfx") && snd_sfxdevice != SNDDEVICE_NONE && DG_sound_module.Init(mission))
        sound_module = &DG_sound_module;
    /* One soundtrack for the pair. Keep positional effects for both views. */
    extern int I_DuoSide(void);
    if (I_DuoSide() != 1 && !M_CheckParm("-nomusic") && snd_musicdevice != SNDDEVICE_NONE)
        music_module = &music_opl_module;
}

void I_ShutdownSound(void)
{
    if (sound_module) { sound_module->Shutdown(); sound_module = NULL; }
    if (music_module) { music_module->Shutdown(); music_module = NULL; }
}

int I_GetSfxLumpNum(sfxinfo_t *sfxinfo)
{
    return sound_module ? sound_module->GetSfxLumpNum(sfxinfo) : 0;
}

void I_UpdateSound(void)
{
    if (sound_module) sound_module->Update();
    if (music_module && music_module->Poll) music_module->Poll();
}

static void clamp(int *vol, int *sep)
{
    if (*sep < 0) *sep = 0; else if (*sep > 254) *sep = 254;
    if (*vol < 0) *vol = 0; else if (*vol > 127) *vol = 127;
}

void I_UpdateSoundParams(int channel, int vol, int sep)
{
    if (!sound_module) return;
    clamp(&vol, &sep);
    sound_module->UpdateSoundParams(channel, vol, sep);
}

int I_StartSound(sfxinfo_t *sfxinfo, int channel, int vol, int sep, int pitch)
{
    if (!sound_module) return 0;
    clamp(&vol, &sep);
    return sound_module->StartSound(sfxinfo, channel, vol, sep, pitch);
}

void I_StopSound(int channel) { if (sound_module) sound_module->StopSound(channel); }

boolean I_SoundIsPlaying(int channel)
{
    return sound_module ? sound_module->SoundIsPlaying(channel) : false;
}

void I_PrecacheSounds(sfxinfo_t *sounds, int num_sounds)
{
    if (sound_module && sound_module->CacheSounds) sound_module->CacheSounds(sounds, num_sounds);
}

void I_InitMusic(void)
{
    if (music_module && !music_module->Init()) {
        fprintf(stderr, "doom: music unavailable (invalid/missing GENMIDI or no audio output)\n");
        music_module = NULL;
    }
}

void I_ShutdownMusic(void)
{
    if (music_module) { music_module->Shutdown(); music_module = NULL; }
}

void I_SetMusicVolume(int volume) { if (music_module) music_module->SetMusicVolume(volume); }
void I_PauseSong(void) { if (music_module) music_module->PauseMusic(); }
void I_ResumeSong(void) { if (music_module) music_module->ResumeMusic(); }
void *I_RegisterSong(void *data, int len) { return music_module ? music_module->RegisterSong(data, len) : NULL; }
void I_UnRegisterSong(void *handle) { if (music_module) music_module->UnRegisterSong(handle); }
void I_PlaySong(void *handle, boolean looping) { if (music_module) music_module->PlaySong(handle, looping); }
void I_StopSong(void) { if (music_module) music_module->StopSong(); }
boolean I_MusicIsPlaying(void) { return music_module ? music_module->MusicIsPlaying() : false; }
void I_InitTimidityConfig(void) { }

void I_BindSoundVariables(void)
{
    M_BindIntVariable("snd_musicdevice",         &snd_musicdevice);
    M_BindIntVariable("snd_sfxdevice",           &snd_sfxdevice);
    M_BindIntVariable("snd_sbport",              &snd_sbport);
    M_BindIntVariable("snd_sbirq",               &snd_sbirq);
    M_BindIntVariable("snd_sbdma",               &snd_sbdma);
    M_BindIntVariable("snd_mport",               &snd_mport);
    M_BindIntVariable("snd_maxslicetime_ms",     &snd_maxslicetime_ms);
    M_BindStringVariable("snd_musiccmd",         &snd_musiccmd);
    M_BindStringVariable("snd_dmxoption",        &snd_dmxoption);
    M_BindIntVariable("snd_samplerate",          &snd_samplerate);
    M_BindIntVariable("snd_cachesize",           &snd_cachesize);
    M_BindIntVariable("opl_io_port",             &opl_io_port);
    M_BindIntVariable("snd_pitchshift",          &snd_pitchshift);
    M_BindStringVariable("music_pack_path",      &music_pack_path);
    M_BindStringVariable("timidity_cfg_path",    &timidity_cfg_path);
    M_BindStringVariable("gus_patch_path",       &gus_patch_path);
    M_BindIntVariable("gus_ram_kb",              &gus_ram_kb);
    M_BindIntVariable("use_libsamplerate",       &use_libsamplerate);
    M_BindFloatVariable("libsamplerate_scale",   &libsamplerate_scale);
}

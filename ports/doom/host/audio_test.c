/* Actual DMX/GENMIDI/MUS/MIDI audio against a deterministic ABI sink.
 * GPL-2.0-or-later. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "audio_host.h"
#include "i_sound.h"
#include "w_wad.h"
#include "z_zone.h"
#include "midifile.h"
static struct pin_abi abi;
const struct pin_abi *__pin_abi = &abi;
const struct pin_abi *pin_abi(void) { return &abi; }
int snd_samplerate = 44100;
static struct { char name[9]; byte *data; unsigned size, actual; int loans; } lumps[4];
static byte *wad;
static unsigned le32(const byte *p) { return p[0] | (unsigned)p[1] << 8 | (unsigned)p[2] << 16 | (unsigned)p[3] << 24; }
void pin_log(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); putchar('\n'); }
int M_snprintf(char *p, size_t n, const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vsnprintf(p, n, fmt, ap); va_end(ap); return r; }
boolean M_StringConcat(char *p, const char *s, size_t n) { size_t l = strlen(p); if (l >= n) return false; return snprintf(p + l, n - l, "%s", s) >= 0; }
void *Z_Malloc(int n, int tag, void *user) { (void)tag; void *p = malloc((size_t)n); assert(p); if (user) *(void **)user = p; return p; }
void Z_Free(void *p) { free(p); }
int W_CheckNumForName(char *name)
{ for (int i = 0; i < 4; i++) if (!strcasecmp(name, lumps[i].name)) return i; return -1; }
int W_LumpLength(unsigned n) { assert(n < 4); return (int)lumps[n].size; }
void *W_CacheLumpNum(int n, int tag) { (void)tag; assert(n >= 0 && n < 4); lumps[n].loans++; return lumps[n].data; }
void W_ReleaseLumpNum(int n) { assert(n >= 0 && n < 4 && lumps[n].loans); lumps[n].loans--; }
void W_ReleaseLumpName(char *name) { W_ReleaseLumpNum(W_CheckNumForName(name)); }
static void fixture(const char *path)
{
    FILE *f = fopen(path, "rb"); assert(f); assert(!fseek(f, 0, SEEK_END)); long size = ftell(f); assert(size > 12); rewind(f);
    wad = malloc((size_t)size); assert(wad && fread(wad, 1, (size_t)size, f) == (size_t)size); fclose(f);
    unsigned n = le32(wad + 4), offset = le32(wad + 8); assert(offset <= (unsigned)size && n <= ((unsigned)size - offset) / 16);
    const char *names[4] = { "GENMIDI", "D_E1M1", "DSPISTOL", "D_INTRO" };
    for (int i = 0; i < 4; i++) for (unsigned j = 0; j < n; j++) {
        const byte *e = wad + offset + j * 16;
        if (!strncmp((const char *)e + 8, names[i], 8)) {
            unsigned at = le32(e), len = le32(e + 4); assert(at <= (unsigned)size && len <= (unsigned)size - at);
            strcpy(lumps[i].name, names[i]); lumps[i].data = wad + at; lumps[i].actual = lumps[i].size = len; break;
        }
    }
    for (int i = 0; i < 4; i++) assert(lumps[i].actual);
}
static void init(void)
{ memset(&abi, 0, sizeof abi); abi.size = sizeof abi; abi.abi_major = 1; abi.abi_minor = 14; host_audio_attach(&abi); }
static void tick(unsigned ms)
{ for (unsigned i = 0; i < ms; i++) { if (music_opl_module.Poll) music_opl_module.Poll(); host_audio_advance(1000); } }
static void clean(void)
{
    DG_sound_module.Shutdown(); music_opl_module.Shutdown();
    assert(!host_audio_live()); for (int i = 0; i < 4; i++) assert(!lumps[i].loans);
}
/* One second C4 in MUS's 140Hz clock, followed by EOT. */
static const byte mus[] = { 'M','U','S',0x1a,9,0,16,0,1,0,0,0,0,0,0,0,0x90,0xbc,100,0x81,0x0c,0x80,60,0,0x60 };
static const byte midi[] = { 'M','T','h','d',0,0,0,6,0,0,0,1,0,70,'M','T','r','k',0,0,0,13,
    0,0x90,60,100,0x81,0x0c,0x80,60,0,0,0xff,0x2f,0 };
static const byte tempo_midi[] = { 'M','T','h','d',0,0,0,6,0,1,0,2,0,70,
    'M','T','r','k',0,0,0,18,0,0xff,0x51,3,7,0xa1,0x20,70,0xff,0x51,3,3,0xd0,0x90,70,0xff,0x2f,0,
    'M','T','r','k',0,0,0,13,0,0x90,60,100,0x81,0x0c,0x80,60,0,0,0xff,0x2f,0 };
static void tempo_and_loop(const char *out)
{
    init(); assert(music_opl_module.Init()); music_opl_module.SetMusicVolume(100);
    void *song = music_opl_module.RegisterSong((void *)tempo_midi, sizeof tempo_midi); assert(song);
    char path[1024]; snprintf(path, sizeof path, "%s/tempo.wav", out); host_audio_output(path);
    music_opl_module.PlaySong(song, false); tick(1200);
    assert(!music_opl_module.MusicIsPlaying() && host_audio_music_frames() == 41895);
    music_opl_module.UnRegisterSong(song); clean(); host_audio_finish();
    init(); assert(music_opl_module.Init()); music_opl_module.SetMusicVolume(100);
    song = music_opl_module.RegisterSong((void *)mus, sizeof mus); assert(song);
    snprintf(path, sizeof path, "%s/loop.wav", out); host_audio_output(path);
    music_opl_module.PlaySong(song, true); tick(2500); assert(music_opl_module.MusicIsPlaying());
    music_opl_module.StopSong(); uint64_t before = host_audio_music_frames(); tick(100);
    assert(!music_opl_module.MusicIsPlaying() && host_audio_music_frames() == before);
    music_opl_module.UnRegisterSong(song); clean(); host_audio_finish();
}
static void synthetic(const char *out, int short_write, int pause)
{
    init(); assert(music_opl_module.Init()); music_opl_module.SetMusicVolume(100);
    void *song = music_opl_module.RegisterSong((void *)mus, sizeof mus); assert(song);
    char path[1024]; snprintf(path, sizeof path, "%s/%s.wav", out, pause == 2 ? "late-pause" : pause ? "pause" : short_write ? "short" : "normal"); host_audio_output(path);
    if (short_write) host_audio_short_writes(512, 3);
    music_opl_module.PlaySong(song, false); tick(pause == 2 ? 1100 : 300);
    if (pause) {
        music_opl_module.PauseMusic(); uint64_t before = host_audio_music_frames(); tick(100);
        assert(host_audio_music_frames() == before); music_opl_module.ResumeMusic();
        host_audio_overlay(1); before = host_audio_music_frames(); tick(100); assert(host_audio_music_frames() == before); host_audio_overlay(0);
    }
    tick(pause == 2 ? 500 : 1300);
    assert(!music_opl_module.MusicIsPlaying());
    uint64_t frames = host_audio_music_frames(); assert(frames >= 52800 && frames <= 53600);
    assert(host_audio_music_peak() > 100);
    printf("synthetic MUS: %llu played frames, peak %u, short=%d pause=%d\n", (unsigned long long)frames, host_audio_music_peak(), short_write, pause);
    music_opl_module.UnRegisterSong(song); clean(); host_audio_finish();
}
int main(int argc, char **argv)
{
    assert(argc == 3); fixture(argv[1]);
    init(); assert(music_opl_module.Init()); music_opl_module.SetMusicVolume(100);
    /* Every strict prefix is malformed/truncated, never a partially parsed song. */
    for (unsigned n = 0; n < sizeof mus; n++) assert(!music_opl_module.RegisterSong((void *)mus, (int)n));
    for (unsigned n = 0; n < sizeof midi; n++) assert(!music_opl_module.RegisterSong((void *)midi, (int)n));
    byte malformed[sizeof mus]; memcpy(malformed, mus, sizeof mus); malformed[21] = 0x50;
    assert(!music_opl_module.RegisterSong(malformed, sizeof malformed));
    /* Rejection must not poison the next valid song's accumulated time. */
    unsigned rng = 1729;
    for (int k = 0; k < 2000; k++) {
        byte mutated[sizeof midi]; memcpy(mutated, midi, sizeof midi);
        rng = rng * 1664525u + 1013904223u; mutated[rng % sizeof mutated] ^= (byte)(rng >> 24);
        void *candidate = music_opl_module.RegisterSong(mutated, sizeof mutated);
        if (candidate) music_opl_module.UnRegisterSong(candidate);
    }
    void *song = music_opl_module.RegisterSong((void *)midi, sizeof midi); assert(song);
    music_opl_module.PlaySong(song, false); tick(1500); assert(!music_opl_module.MusicIsPlaying());
    music_opl_module.UnRegisterSong(song); clean();
    synthetic(argv[2], 0, 0); synthetic(argv[2], 1, 0); synthetic(argv[2], 0, 1); synthetic(argv[2], 0, 2);
    tempo_and_loop(argv[2]);
    init(); assert(DG_sound_module.Init(true));
    sfxinfo_t pistol = { .name = "pistol" }; int channel = DG_sound_module.StartSound(&pistol, 0, 127, 0);
    assert(channel == 0 && DG_sound_module.SoundIsPlaying(channel));
    char sfx_path[1024]; snprintf(sfx_path, sizeof sfx_path, "%s/sfx.wav", argv[2]); host_audio_output(sfx_path);
    uint32_t samples = le32(lumps[2].data + 4) - 32, rate = lumps[2].data[2] | (unsigned)lumps[2].data[3] << 8;
    byte *original = malloc(samples); assert(original); memcpy(original, lumps[2].data + 24, samples);
    memset(lumps[2].data + 24, 128, samples); /* OS must own the copied PCM now. */
    host_audio_advance((uint64_t)samples * 1000000 / rate + 50000);
    assert(!DG_sound_module.SoundIsPlaying(0));
    assert(host_audio_sfx_frames() == ((uint64_t)samples * 44100 + rate - 1) / rate);
    memcpy(lumps[2].data + 24, original, samples); free(original); host_audio_finish();
    assert(DG_sound_module.StartSound(&pistol, 0, 127, 127) == 0);
    DG_sound_module.UpdateSoundParams(0, 0, 254); DG_sound_module.StopSound(0);
    assert(!DG_sound_module.SoundIsPlaying(0));
    sfxinfo_t linked = { .name = "chgun", .link = &pistol, .pitch = 150 };
    uint64_t sfx_before = host_audio_sfx_frames();
    assert(DG_sound_module.StartSound(&linked, 30, 127, 254) == 30);
    host_audio_advance((uint64_t)samples * 1000000 / rate + 50000);
    assert(!DG_sound_module.SoundIsPlaying(30));
    uint64_t pitched = host_audio_sfx_frames() - sfx_before;
    uint64_t expected = ((uint64_t)samples * 44100 * 128 + rate * 150 - 1) / (rate * 150);
    assert(pitched >= expected - 1 && pitched <= expected + 1);
    unsigned save_size = lumps[2].size; byte save_header = lumps[2].data[0];
    DG_sound_module.Shutdown(); DG_sound_module.Init(true);
    for (unsigned n = 0; n < 8; n++) { lumps[2].size = n; assert(DG_sound_module.StartSound(&pistol, 0, 127, 127) < 0); }
    lumps[2].size = save_size; lumps[2].data[0] = 0; assert(DG_sound_module.StartSound(&pistol, 0, 127, 127) < 0); lumps[2].data[0] = save_header;
    assert(DG_sound_module.StartSound(&pistol, 31, 127, 127) == 31); assert(DG_sound_module.StartSound(&pistol, 32, 127, 127) < 0);
    assert(music_opl_module.Init()); music_opl_module.SetMusicVolume(100); song = music_opl_module.RegisterSong(lumps[1].data, (int)lumps[1].size); assert(song);
    char path[1024]; snprintf(path, sizeof path, "%s/freedoom-e1m1.wav", argv[2]); host_audio_output(path);
    music_opl_module.PlaySong(song, true); tick(10000); assert(music_opl_module.MusicIsPlaying() && host_audio_music_peak() > 100);
    music_opl_module.PauseMusic(); uint64_t before = host_audio_music_frames(); tick(100); assert(before == host_audio_music_frames());
    music_opl_module.ResumeMusic(); tick(1000);
    music_opl_module.UnRegisterSong(song); tick(10); assert(!music_opl_module.MusicIsPlaying());
    clean(); host_audio_finish();
    for (unsigned n = 0; n < 11908; n += 97) { lumps[0].size = n; assert(!music_opl_module.Init()); assert(!host_audio_live()); }
    lumps[0].size = lumps[0].actual; save_header = lumps[0].data[0]; lumps[0].data[0] = 0; assert(!music_opl_module.Init()); assert(!host_audio_live()); lumps[0].data[0] = save_header;
    abi.size = 16; assert(!music_opl_module.Init()); assert(!host_audio_live());
    free(wad); puts("Doom audio: real Freedoom SFX/GENMIDI/music, exact timing, short writes, pause/overlay, bad/truncated data and cleanup passed");
    return 0;
}

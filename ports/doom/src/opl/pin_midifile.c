/* Bounded, in-memory Standard MIDI file reader for the OPL sequencer.
 * Copyright (C) 2026 The Pinstant authors. GPL-2.0-or-later.
 * Implements Chocolate Doom's midifile.h interface, with no temporary files. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "doomtype.h"
#include "midifile.h"

#define MAX_TRACKS 32
#define MAX_EVENTS 65536
#define MAX_BYTES (1024 * 1024)
struct midi_track { midi_event_t *events; unsigned count, capacity; };
struct midi_file_s { byte *data; unsigned division, tracks, total; struct midi_track track[MAX_TRACKS]; };
struct midi_track_iter_s { struct midi_track *track; unsigned position, loop; };
static unsigned be16(const byte *p) { return (unsigned)p[0] << 8 | p[1]; }
static uint32_t be32(const byte *p) { return (uint32_t)be16(p) << 16 | be16(p + 2); }
static int vlq(const byte **p, const byte *end, unsigned *out)
{
    unsigned n = 0;
    for (int i = 0; i < 4 && *p < end; i++) { unsigned v = *(*p)++; n = n << 7 | (v & 127); if (!(v & 128)) { *out = n; return 1; } }
    return 0;
}
static int append(midi_file_t *f, struct midi_track *t, const midi_event_t *event)
{
    if (f->total >= MAX_EVENTS) return 0;
    if (t->count == t->capacity) {
        unsigned cap = t->capacity ? t->capacity * 2 : 64;
        midi_event_t *events = realloc(t->events, cap * sizeof *events);
        if (!events) return 0;
        t->events = events; t->capacity = cap;
    }
    t->events[t->count++] = *event; f->total++; return 1;
}
static int track(midi_file_t *f, struct midi_track *t, const byte *p, const byte *end)
{
    unsigned running = 0;
    while (p < end) {
        midi_event_t e = {0}; unsigned status, count;
        if (!vlq(&p, end, &e.delta_time) || p == end) return 0;
        if (*p & 128) { status = *p++; if (status < 0xf0) running = status; }
        else { if (!running) return 0; status = running; }
        if (status < 0xf0) {
            e.event_type = (midi_event_type_t)(status & 0xf0); e.data.channel.channel = status & 15;
            count = e.event_type == MIDI_EVENT_PROGRAM_CHANGE || e.event_type == MIDI_EVENT_CHAN_AFTERTOUCH ? 1 : 2;
            if ((size_t)(end - p) < count || p[0] & 128 || (count == 2 && p[1] & 128)) return 0;
            e.data.channel.param1 = *p++; if (count == 2) e.data.channel.param2 = *p++;
        } else if (status == 0xff) {
            e.event_type = MIDI_EVENT_META;
            if (p == end) return 0;
            e.data.meta.type = *p++;
            if (!vlq(&p, end, &count) || count > (size_t)(end - p)) return 0;
            e.data.meta.length = count; e.data.meta.data = (byte *)p;
            if (e.data.meta.type == MIDI_META_SET_TEMPO && (count != 3 || !(p[0] | p[1] | p[2]))) return 0;
            if (e.data.meta.type == MIDI_META_END_OF_TRACK && count) return 0;
            p += count;
        } else if (status == 0xf0 || status == 0xf7) {
            e.event_type = (midi_event_type_t)status; running = 0;
            if (!vlq(&p, end, &count) || count > (size_t)(end - p)) return 0;
            e.data.sysex.length = count; e.data.sysex.data = (byte *)p; p += count;
        } else return 0;
        if (!append(f, t, &e)) return 0;
        if (e.event_type == MIDI_EVENT_META && e.data.meta.type == MIDI_META_END_OF_TRACK) return 1;
    }
    return 0; /* Missing EOT is rejected rather than looping a broken track. */
}
void MIDI_FreeFile(midi_file_t *f)
{ if (f) { for (unsigned i = 0; i < f->tracks; i++) free(f->track[i].events); free(f->data); free(f); } }
midi_file_t *MIDI_LoadMemory(const void *data, size_t length)
{
    const byte *raw = data;
    if (!data || length < 14 || length > MAX_BYTES || memcmp(raw, "MThd", 4)) return NULL;
    uint32_t header = be32(raw + 4); unsigned format = be16(raw + 8), n = be16(raw + 10), division = be16(raw + 12);
    if (header < 6 || header > length - 8 || format > 1 || !n || n > MAX_TRACKS || (!format && n != 1) || !division || division & 0x8000) return NULL;
    midi_file_t *f = calloc(1, sizeof *f); if (!f) return NULL;
    f->data = malloc(length); if (!f->data) { free(f); return NULL; }
    memcpy(f->data, data, length); f->division = division; f->tracks = n;
    const byte *p = f->data + 8 + header, *end = f->data + length;
    for (unsigned i = 0; i < n; i++) {
        if (end - p < 8 || memcmp(p, "MTrk", 4)) goto bad;
        uint32_t size = be32(p + 4); p += 8;
        if (size > (size_t)(end - p) || !track(f, &f->track[i], p, p + size)) goto bad;
        p += size;
    }
    return f;
bad:
    MIDI_FreeFile(f); return NULL;
}
unsigned MIDI_NumTracks(midi_file_t *f) { return f ? f->tracks : 0; }
unsigned MIDI_GetFileTimeDivision(midi_file_t *f) { return f ? f->division : 0; }
midi_track_iter_t *MIDI_IterateTrack(midi_file_t *f, unsigned n)
{
    if (!f || n >= f->tracks) return NULL;
    midi_track_iter_t *it = calloc(1, sizeof *it); if (it) it->track = &f->track[n]; return it;
}
void MIDI_FreeIterator(midi_track_iter_t *it) { free(it); }
unsigned MIDI_GetDeltaTime(midi_track_iter_t *it)
{ return it && it->position < it->track->count ? it->track->events[it->position].delta_time : 0; }
int MIDI_GetNextEvent(midi_track_iter_t *it, midi_event_t **e)
{ if (!it || !e || it->position >= it->track->count) return 0; *e = &it->track->events[it->position++]; return 1; }
void MIDI_RestartIterator(midi_track_iter_t *it) { if (it) it->position = 0; }
void MIDI_SetLoopPoint(midi_track_iter_t *it) { if (it) it->loop = it->position; }
void MIDI_RestartAtLoopPoint(midi_track_iter_t *it) { if (it) it->position = it->loop; }

// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// The audio device of SDL 2, for one user: Exult's mixer (audio/AudioMixer.cc).
// The port kit's audio task on core 1 asks for sound at the codec's rate. The
// mixer runs in that task: the music's OPL synthesizer and the speech. It
// works at half the codec's rate, because the synthesizer costs as much as
// its rate, and this file makes two frames out of one.
//
// The PC tests build this file too, over tools/host/pc_audio.cc.

#include <SDL.h>
#include <pthread.h>
#include <string.h>

#include "tpk_audio.h"
#include "u7_sys.h"

#define CODEC_RATE  TPK_AUDIO_SAMPLE_RATE
#define ENGINE_RATE (CODEC_RATE / 2)
#define CHUNK       256  // engine frames in one call of the mixer
#define DEVICE      2    // any number above 1

static pthread_mutex_t   lock;  // held while the mixer runs; the game takes it to change a voice
static SDL_AudioCallback callback;
static void*             callback_data;
static int               channels;
static volatile bool     open_now, paused = true;
static bool              task_runs;

static int16_t mixed[CHUNK * 2];
static int16_t last[2];  // the engine frame before this chunk

static u7_sound_stats_t stats;

static void fill(int16_t* out, int frames)
{
    const double t0 = u7_cost();
    while (frames > 0) {
        const int n = frames / 2 < CHUNK ? frames / 2 : CHUNK;
        if (n == 0) {
            memset(out, 0, (size_t)frames * 2 * sizeof(int16_t));
            break;
        }
        pthread_mutex_lock(&lock);
        const bool sounds = open_now && !paused;
        if (sounds) {
            callback(callback_data, (Uint8*)mixed, n * channels * (int)sizeof(int16_t));
        }
        pthread_mutex_unlock(&lock);
        if (!sounds) {
            memset(mixed, 0, sizeof(mixed));
        }
        for (int i = 0; i < n; i++) {
            const int l = channels == 2 ? mixed[2 * i] : mixed[i];
            const int r = channels == 2 ? mixed[2 * i + 1] : l;
            // The frame between two frames is half of each.
            out[0]  = (int16_t)((last[0] + l) >> 1);
            out[1]  = (int16_t)((last[1] + r) >> 1);
            out[2]  = (int16_t)l;
            out[3]  = (int16_t)r;
            out    += 4;
            last[0] = (int16_t)l;
            last[1] = (int16_t)r;
            const int a = l < 0 ? -l : l;
            if (a > stats.peak) {
                stats.peak = a;
            }
        }
        frames -= 2 * n;
        stats.frames += 2 * (unsigned)n;
    }
    const double t = u7_cost() - t0;
    stats.cost += t;
    if (t > stats.longest) {
        stats.longest = t;
    }
}

u7_sound_stats_t u7_sound_take_stats(void)
{
    const u7_sound_stats_t s = stats;
    memset(&stats, 0, sizeof(stats));
    return s;
}

SDL_AudioDeviceID SDL_OpenAudioDevice(const char* device, int iscapture, const SDL_AudioSpec* desired,
                                      SDL_AudioSpec* obtained, int allowed_changes)
{
    (void)device;
    (void)allowed_changes;
    if (iscapture || open_now || desired->callback == NULL) {
        SDL_SetError("One audio device, for playing");
        return 0;
    }
    if (!task_runs) {
        pthread_mutexattr_t a;
        pthread_mutexattr_init(&a);
        pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
        pthread_mutex_init(&lock, &a);
    }
    channels      = desired->channels == 1 ? 1 : 2;
    callback      = desired->callback;
    callback_data = desired->userdata;
    if (obtained != NULL) {
        *obtained          = *desired;
        obtained->freq     = ENGINE_RATE;
        obtained->format   = AUDIO_S16SYS;
        obtained->channels = (Uint8)channels;
        obtained->silence  = 0;
        obtained->samples  = CHUNK;
        obtained->size     = CHUNK * (Uint32)channels * sizeof(int16_t);
    }
    paused   = true;
    open_now = true;
    if (!task_runs) {
        if (tpk_audio_start(fill) != ESP_OK) {
            open_now = false;
            SDL_SetError("The codec did not start");
            return 0;
        }
        task_runs = true;
    }
    return DEVICE;
}

// The task goes on with silence: a stop and a start click in the speaker.
void SDL_CloseAudioDevice(SDL_AudioDeviceID dev)
{
    if (dev != DEVICE || !open_now) {
        return;
    }
    pthread_mutex_lock(&lock);
    open_now = false;
    pthread_mutex_unlock(&lock);
}

void u7_sound_stop(void)
{
    if (task_runs) {
        paused    = true;
        task_runs = false;
        tpk_audio_stop();
    }
}

void SDL_PauseAudioDevice(SDL_AudioDeviceID dev, int pause_on)
{
    if (dev == DEVICE) {
        paused = pause_on != 0;
    }
}

void SDL_LockAudioDevice(SDL_AudioDeviceID dev)
{
    if (dev == DEVICE && open_now) {
        pthread_mutex_lock(&lock);
    }
}

void SDL_UnlockAudioDevice(SDL_AudioDeviceID dev)
{
    if (dev == DEVICE && open_now) {
        pthread_mutex_unlock(&lock);
    }
}

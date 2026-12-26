// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// The audio device of SDL 2. This build has no sound: there is no device,
// and the engine goes on without (audio/Audio.cc, Audio::Init()).

#include <SDL.h>

SDL_AudioDeviceID SDL_OpenAudioDevice(const char* device, int iscapture, const SDL_AudioSpec* desired,
                                      SDL_AudioSpec* obtained, int allowed_changes)
{
    (void)device;
    (void)iscapture;
    (void)desired;
    (void)obtained;
    (void)allowed_changes;
    SDL_SetError("No sound in this build");
    return 0;
}

void SDL_CloseAudioDevice(SDL_AudioDeviceID dev)
{
    (void)dev;
}

void SDL_PauseAudioDevice(SDL_AudioDeviceID dev, int pause_on)
{
    (void)dev;
    (void)pause_on;
}

void SDL_LockAudioDevice(SDL_AudioDeviceID dev)
{
    (void)dev;
}

void SDL_UnlockAudioDevice(SDL_AudioDeviceID dev)
{
    (void)dev;
}

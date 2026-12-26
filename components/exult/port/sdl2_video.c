// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// The video part of SDL 2 that Exult still uses here: 8-bit surfaces with a
// palette, and a window that is only a name. After tanmatsu-homm2's
// port/sdl2_video.c (f7dba7e). The picture goes to the panel in
// port/u7_picture.c, called from port/u7_imagewin.cc.

#include <SDL.h>

#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"

static char const TAG[] = "sdl-video";

struct SDL_Window {
    int w, h;
};

// Surfaces

static SDL_PixelFormat* new_format(Uint32 format, int depth)
{
    SDL_PixelFormat* f = (SDL_PixelFormat*)calloc(1, sizeof(SDL_PixelFormat));
    if (f == NULL) {
        return NULL;
    }
    f->format        = format;
    f->BitsPerPixel  = (Uint8)(format ? SDL_BITSPERPIXEL(format) : depth);
    f->BytesPerPixel = (Uint8)(format ? SDL_BYTESPERPIXEL(format) : (depth + 7) / 8);
    f->refcount      = 1;
    if (f->BytesPerPixel == 1) {
        SDL_Palette* p = (SDL_Palette*)calloc(1, sizeof(SDL_Palette));
        SDL_Color*   c = (SDL_Color*)calloc(256, sizeof(SDL_Color));
        if (p == NULL || c == NULL) {
            free(p);
            free(c);
            free(f);
            return NULL;
        }
        for (int i = 0; i < 256; i++) {
            c[i].r = c[i].g = c[i].b = (Uint8)i;
            c[i].a                   = 255;
        }
        p->ncolors  = 256;
        p->colors   = c;
        p->version  = 1;
        p->refcount = 1;
        f->palette  = p;
    } else if (f->BytesPerPixel == 4) {
        f->Rmask  = 0x00FF0000;
        f->Gmask  = 0x0000FF00;
        f->Bmask  = 0x000000FF;
        f->Amask  = 0xFF000000;
        f->Rshift = 16;
        f->Gshift = 8;
        f->Ashift = 24;
    }
    return f;
}

static void free_format(SDL_PixelFormat* f)
{
    if (f == NULL) {
        return;
    }
    if (f->palette != NULL) {
        free(f->palette->colors);
        free(f->palette);
    }
    free(f);
}

SDL_PixelFormat* SDL_AllocFormat(Uint32 pixel_format)
{
    return new_format(pixel_format, 0);
}

void SDL_FreeFormat(SDL_PixelFormat* format)
{
    free_format(format);
}

Uint32 SDL_MapRGB(const SDL_PixelFormat* format, Uint8 r, Uint8 g, Uint8 b)
{
    if (format != NULL && format->BytesPerPixel == 1) {
        return 0;
    }
    return 0xFF000000u | ((Uint32)r << 16) | ((Uint32)g << 8) | b;
}

SDL_Surface* SDL_CreateRGBSurface(Uint32 flags, int width, int height, int depth, Uint32 Rmask, Uint32 Gmask,
                                  Uint32 Bmask, Uint32 Amask)
{
    (void)flags;
    (void)Rmask;
    (void)Gmask;
    (void)Bmask;
    (void)Amask;
    if (depth != 8 && depth != 32) {
        SDL_SetError("No %d-bit surfaces", depth);
        return NULL;
    }
    SDL_Surface* s = (SDL_Surface*)calloc(1, sizeof(SDL_Surface));
    if (s == NULL) {
        return NULL;
    }
    s->format = new_format(depth == 8 ? SDL_PIXELFORMAT_INDEX8 : SDL_PIXELFORMAT_ARGB8888, depth);
    if (s->format == NULL) {
        free(s);
        return NULL;
    }
    s->w           = width;
    s->h           = height;
    s->pitch       = (width * s->format->BytesPerPixel + 3) & ~3;
    s->refcount    = 1;
    s->clip_rect.w = width;
    s->clip_rect.h = height;
    const size_t size = (size_t)s->pitch * (height > 0 ? height : 1);
    s->pixels         = heap_caps_aligned_calloc(64, 1, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s->pixels == NULL) {
        ESP_LOGW(TAG, "No memory for a %dx%d surface of %d bits", width, height, depth);
        free_format(s->format);
        free(s);
        SDL_OutOfMemory();
        return NULL;
    }
    return s;
}

void SDL_FreeSurface(SDL_Surface* s)
{
    if (s == NULL || --s->refcount > 0) {
        return;
    }
    if (!(s->flags & SDL_PREALLOC)) {
        heap_caps_free(s->pixels);
    }
    free_format(s->format);
    free(s);
}

int SDL_LockSurface(SDL_Surface* s)
{
    if (s != NULL) {
        s->locked++;
    }
    return 0;
}

void SDL_UnlockSurface(SDL_Surface* s)
{
    if (s != NULL && s->locked > 0) {
        s->locked--;
    }
}

int SDL_SetPaletteColors(SDL_Palette* palette, const SDL_Color* colors, int first, int ncolors)
{
    if (palette == NULL || colors == NULL) {
        return -1;
    }
    for (int i = 0; i < ncolors && first + i < palette->ncolors; i++) {
        palette->colors[first + i] = colors[i];
    }
    palette->version++;
    return 0;
}

// Pixels that belong to someone else (gamemgr/bggame.cc, SDL_SurfaceOwner).
SDL_Surface* SDL_CreateRGBSurfaceFrom(void* pixels, int width, int height, int depth, int pitch, Uint32 Rmask,
                                      Uint32 Gmask, Uint32 Bmask, Uint32 Amask)
{
    (void)Rmask;
    (void)Gmask;
    (void)Bmask;
    (void)Amask;
    if (depth != 8 && depth != 32) {
        SDL_SetError("No %d-bit surfaces", depth);
        return NULL;
    }
    SDL_Surface* s = (SDL_Surface*)calloc(1, sizeof(SDL_Surface));
    if (s == NULL) {
        return NULL;
    }
    s->format = new_format(depth == 8 ? SDL_PIXELFORMAT_INDEX8 : SDL_PIXELFORMAT_ARGB8888, depth);
    if (s->format == NULL) {
        free(s);
        return NULL;
    }
    s->flags    = SDL_PREALLOC;
    s->w        = width;
    s->h        = height;
    s->pitch    = pitch;
    s->pixels   = pixels;
    s->refcount = 1;
    return s;
}

// Only for the window's icon, which nobody sees.
int SDL_FillRect(SDL_Surface* dst, const SDL_Rect* rect, Uint32 color)
{
    (void)dst;
    (void)rect;
    (void)color;
    return 0;
}

int SDL_SetColorKey(SDL_Surface* surface, int flag, Uint32 key)
{
    (void)surface;
    (void)flag;
    (void)key;
    return 0;
}

SDL_Window* SDL_CreateWindow(const char* title, int x, int y, int w, int h, Uint32 flags)
{
    (void)title;
    (void)x;
    (void)y;
    (void)flags;
    SDL_Window* win = (SDL_Window*)calloc(1, sizeof(SDL_Window));
    if (win != NULL) {
        win->w = w;
        win->h = h;
    }
    return win;
}

void SDL_DestroyWindow(SDL_Window* window)
{
    free(window);
}

void SDL_SetWindowTitle(SDL_Window* window, const char* title)
{
    (void)window;
    (void)title;
}

void SDL_SetWindowIcon(SDL_Window* window, SDL_Surface* icon)
{
    (void)window;
    (void)icon;
}

void SDL_SetWindowGrab(SDL_Window* window, SDL_bool grabbed)
{
    (void)window;
    (void)grabbed;
}

// The game draws its own pointer (mouse.cc).
int SDL_ShowCursor(int toggle)
{
    (void)toggle;
    return SDL_DISABLE;
}

int SDL_GetDesktopDisplayMode(int displayIndex, SDL_DisplayMode* mode)
{
    (void)displayIndex;
    memset(mode, 0, sizeof(*mode));
    mode->format       = SDL_PIXELFORMAT_RGB565;
    mode->w            = 800;
    mode->h            = 480;
    mode->refresh_rate = 60;
    return 0;
}

void SDL_VideoQuit(void)
{
}

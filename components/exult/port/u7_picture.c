// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// The game's 8-bit picture on the badge's panel (u7_sys.h). After
// tanmatsu-homm2's port/sdl2_video.c (f7dba7e).
//
// Exult draws into one 8-bit picture and says which rectangle changed. This
// file converts what is stale in a free RGB565 picture through the palette
// and offers that to tpk_display, whose task scales and turns it onto the
// panel: 400x240 is doubled and fills it. Each of the pictures keeps its own
// stale rectangle: a picture that was on the panel two presents ago misses
// the changes of both.

#include <SDL_rect.h>
#include <SDL_stdinc.h>
#include <stdio.h>

#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdl2_tanmatsu.h"
#include "tpk_crashlog.h"
#include "tpk_display.h"
#include "u7_sys.h"

static char const TAG[] = "u7-picture";

#define PANEL_W 800
#define PANEL_H 480

#define PICTURES 2
static Uint16*  pictures[PICTURES];  // RGB565
static SDL_Rect stale[PICTURES];     // what each picture has not seen yet; w == 0: nothing
static int      picture_w, picture_h;
static bool     display_ready;
static unsigned frame_number;

static Uint16 lut[256];  // palette index to RGB565

static bool    show_fps;
static int     fps_now, fps_count;
static int64_t fps_second_start;
#ifndef U7_RELEASE
static int64_t stat_convert_us, stat_present_us, stat_start;
static int64_t stat_pixels;
static int     stat_frames;
#endif

static void stale_all(void)
{
    for (int i = 0; i < PICTURES; i++) {
        stale[i] = (SDL_Rect){0, 0, picture_w, picture_h};
    }
}

bool u7_picture_size(int w, int h)
{
    if (w == picture_w && h == picture_h && display_ready) {
        stale_all();
        return true;
    }
    if (w > PANEL_W || h > PANEL_H) {
        return false;
    }
    Uint16* fresh[PICTURES];
    for (int i = 0; i < PICTURES; i++) {
        fresh[i] = tpk_display_alloc_buffer(w, h);
        if (fresh[i] == NULL) {
            while (i-- > 0) {
                heap_caps_free(fresh[i]);
            }
            ESP_LOGE(TAG, "No memory for a %dx%d picture", w, h);
            return false;
        }
    }
    if (display_ready) {
        tpk_display_present_wait();
    }
    tpk_display_set_pixel_aspect(1.0f);
    const esp_err_t res = display_ready ? tpk_display_set_picture_size(w, h) : tpk_display_init(w, h);
    if (res != ESP_OK) {
        for (int i = 0; i < PICTURES; i++) {
            heap_caps_free(fresh[i]);
        }
        ESP_LOGE(TAG, "Display set-up failed: %s", esp_err_to_name(res));
        return false;
    }
    for (int i = 0; i < PICTURES; i++) {
        heap_caps_free(pictures[i]);
        pictures[i] = fresh[i];
    }
    picture_w     = w;
    picture_h     = h;
    display_ready = true;
    stale_all();
    ESP_LOGI(TAG, "Picture %dx%d", w, h);
    return true;
}

static void stale_add(SDL_Rect* s, SDL_Rect r)
{
    if (s->w == 0 || s->h == 0) {
        *s = r;
        return;
    }
    const int x0 = s->x < r.x ? s->x : r.x;
    const int y0 = s->y < r.y ? s->y : r.y;
    const int x1 = s->x + s->w > r.x + r.w ? s->x + s->w : r.x + r.w;
    const int y1 = s->y + s->h > r.y + r.h ? s->y + s->h : r.y + r.h;
    *s           = (SDL_Rect){x0, y0, x1 - x0, y1 - y0};
}


// The colour conversion

static IRAM_ATTR __attribute__((noinline)) void convert_cpu(Uint16* out, const Uint8* in, int n)
{
    int i = 0;
    for (; i < n && ((uintptr_t)(in + i) & 3) != 0; i++) {
        out[i] = lut[in[i]];
    }
    if (((uintptr_t)(out + i) & 3) == 0) {
        for (; i + 4 <= n; i += 4) {
            const uint32_t p = *(const uint32_t*)(in + i);
            uint32_t*      q = (uint32_t*)(out + i);
            q[0]             = lut[p & 0xFF] | ((uint32_t)lut[(p >> 8) & 0xFF] << 16);
            q[1]             = lut[(p >> 16) & 0xFF] | ((uint32_t)lut[p >> 24] << 16);
        }
    }
    for (; i < n; i++) {
        out[i] = lut[in[i]];
    }
}

// A 3x5 digit font for the frame rate, one bit for each pixel, top row first.
static const Uint16 digit_font[10] = {
    075557, 022222, 071747, 071717, 055711, 074717, 074757, 071111, 075757, 075717,
};

static void draw_fps(Uint16* picture, int w)
{
    char text[8];
    int  len = snprintf(text, sizeof(text), "%d", fps_now);
    for (int c = 0; c < len; c++) {
        const Uint16 glyph = digit_font[text[c] - '0'];
        for (int y = 0; y < 5; y++) {
            for (int x = 0; x < 3; x++) {
                const bool on = (glyph >> (14 - (y * 3 + x))) & 1;
                for (int sy = 0; sy < 2; sy++) {
                    Uint16* p = picture + (2 + y * 2 + sy) * w + 2 + c * 8 + x * 2;
                    p[0] = p[1] = on ? 0xFFFF : 0;
                }
            }
        }
    }
}

void u7_picture_show(const uint8_t* bits, int pitch, const uint8_t* rgb, bool new_palette, int x, int y, int w, int h)
{
    tpk_crashlog_progress();
    if (!display_ready) {
        return;
    }
    if (new_palette) {
        for (int i = 0; i < 256; i++, rgb += 3) {
            lut[i] = (Uint16)(((rgb[0] >> 3) << 11) | ((rgb[1] >> 2) << 5) | (rgb[2] >> 3));
        }
        stale_all();
    } else {
        for (int i = 0; i < PICTURES; i++) {
            stale_add(&stale[i], (SDL_Rect){x, y, w, h});
        }
    }
    // A picture that the panel does not hold. With both offered, wait for
    // the panel: then at most one is busy.
    int p = -1;
    for (int tries = 0; tries < 2 && p < 0; tries++) {
        for (int i = 0; i < PICTURES; i++) {
            if (!tpk_display_picture_busy(pictures[i]) && (p < 0 || stale[i].w * stale[i].h < stale[p].w * stale[p].h)) {
                p = i;
            }
        }
        if (p < 0) {
            tpk_display_present_wait();
        }
    }
    if (p < 0) {
        return;
    }
    SDL_Rect r = stale[p];
    if (show_fps) {
        stale_add(&r, (SDL_Rect){0, 0, 48, 16});
    }
    if (r.w <= 0 || r.h <= 0) {
        return;  // nothing new to show
    }
#ifndef U7_RELEASE
    const int64_t t0 = esp_timer_get_time();
#endif
    Uint16* picture = pictures[p];
    for (int row = r.y; row < r.y + r.h; row++) {
        convert_cpu(picture + row * picture_w + r.x, bits + row * pitch + r.x, r.w);
    }
    stale[p] = (SDL_Rect){0, 0, 0, 0};
    if (show_fps) {
        draw_fps(picture, picture_w);
    }
#ifndef U7_RELEASE
    const int64_t t1 = esp_timer_get_time();
#endif
    tpk_display_present_async(picture);
    frame_number++;

    const int64_t now = esp_timer_get_time();
    fps_count++;
    if (now - fps_second_start >= 1000000) {
        fps_now          = (int)((fps_count * 1000000LL + 500000) / (now - fps_second_start));
        fps_count        = 0;
        fps_second_start = now;
    }
#ifndef U7_RELEASE
    stat_convert_us += t1 - t0;
    stat_present_us += now - t1;
    stat_pixels += (int64_t)r.w * r.h;
    stat_frames++;
    if (stat_start == 0) {
        stat_start = now;
        stat_frames = 0;
        stat_convert_us = stat_present_us = stat_pixels = 0;
    } else if (now - stat_start >= 5000000 && stat_frames > 0) {
        ESP_LOGI(TAG, "%d presents in 5 s at %dx%d: %d us colour conversion each, %d us offering, %d%% of the picture",
                 stat_frames, picture_w, picture_h, (int)(stat_convert_us / stat_frames), (int)(stat_present_us / stat_frames),
                 (int)(stat_pixels * 100 / stat_frames / (picture_w * picture_h)));
        stat_start = now;
        stat_frames = 0;
        stat_convert_us = stat_present_us = stat_pixels = 0;
    }
#endif
}

unsigned sdl2_video_frame_number(void)
{
    return frame_number;
}

void sdl2_video_toggle_fps(void)
{
    show_fps = !show_fps;
    stale_all();
}

void sdl2_video_size(int* w, int* h)
{
    *w = picture_w ? picture_w : PANEL_W;
    *h = picture_h ? picture_h : PANEL_H;
}

void sdl2_video_stop(void)
{
    if (display_ready) {
        tpk_display_present_wait_ms(500);
    }
}

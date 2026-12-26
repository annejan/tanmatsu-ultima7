// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// After tanmatsu-fallout's port/sdl2_core.c (03ccd73), by way of tanmatsu-homm2.
//
// The parts of SDL2 that Exult uses and that are not video, input or
// sound: start-up, errors, hints, time, timers and a few string functions.

#include <SDL.h>

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static char const TAG[] = "sdl-core";

// Start-up

static Uint32 initialized;

int SDL_Init(Uint32 flags)
{
    return SDL_InitSubSystem(flags);
}

int SDL_InitSubSystem(Uint32 flags)
{
    initialized |= flags;
    return 0;
}

void SDL_QuitSubSystem(Uint32 flags)
{
    initialized &= ~flags;
}

Uint32 SDL_WasInit(Uint32 flags)
{
    return initialized & (flags ? flags : 0xFFFFFFFFu);
}

void SDL_Quit(void)
{
    initialized = 0;
}

SDL_bool SDL_SetHint(const char* name, const char* value)
{
    (void)name;
    (void)value;
    return SDL_TRUE;
}

// Errors

static char error_text[256];

int SDL_SetError(SDL_PRINTF_FORMAT_STRING const char* fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(error_text, sizeof(error_text), fmt, ap);
    va_end(ap);
    ESP_LOGW(TAG, "%s", error_text);
    return -1;
}

const char* SDL_GetError(void)
{
    return error_text;
}

int SDL_Error(SDL_errorcode code)
{
    return SDL_SetError(code == SDL_ENOMEM ? "Out of memory" : "SDL error %d", (int)code);
}

// Time

Uint32 SDL_GetTicks(void)
{
    return (Uint32)(esp_timer_get_time() / 1000);
}

void SDL_Delay(Uint32 ms)
{
    // Ticks are 1 ms here (CONFIG_FREERTOS_HZ). Never a wait of no tick.
    const TickType_t ticks = pdMS_TO_TICKS(ms);
    if (ticks > 0) {
        vTaskDelay(ticks);
    } else if (ms > 0) {
        vTaskDelay(1);
    }
}

// Timers. esp_timer keeps the time; the callbacks run on a task of their
// own: the esp_timer task runs at priority 22 on the game's core with a
// small stack, and a callback of the game that loops there would stop the
// game. The callback returns the next interval, or 0 to stop.

typedef struct {
    SDL_TimerCallback  callback;
    void*              param;
    esp_timer_handle_t timer;
    SDL_TimerID        id;
} sdl_timer_t;

#define MAX_TIMERS 8
static sdl_timer_t   timers[MAX_TIMERS];
static SDL_TimerID   next_id = 1;
static QueueHandle_t timer_queue;  // ids of timers that are due

static void timer_due(void* arg)
{
    const SDL_TimerID id = ((sdl_timer_t*)arg)->id;
    xQueueSend(timer_queue, &id, 0);
}

static void timer_task(void* arg)
{
    (void)arg;
    SDL_TimerID id;
    for (;;) {
        if (xQueueReceive(timer_queue, &id, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        for (int i = 0; i < MAX_TIMERS; i++) {
            sdl_timer_t* t = &timers[i];
            if (t->timer == NULL || t->id != id) {
                continue;
            }
            const Uint32 interval = t->callback(0, t->param);
            if (interval > 0 && t->timer != NULL && t->id == id) {
                esp_timer_start_once(t->timer, (uint64_t)interval * 1000);
            }
            break;
        }
    }
}

SDL_TimerID SDL_AddTimer(Uint32 interval, SDL_TimerCallback callback, void* param)
{
    if (timer_queue == NULL) {
        timer_queue = xQueueCreate(16, sizeof(SDL_TimerID));
        if (timer_queue == NULL ||
            xTaskCreatePinnedToCore(timer_task, "sdl-timers", 8192, NULL, 4, NULL, 1) != pdPASS) {
            SDL_SetError("Could not start the timer task");
            return 0;
        }
    }
    for (int i = 0; i < MAX_TIMERS; i++) {
        sdl_timer_t* t = &timers[i];
        if (t->timer != NULL) {
            continue;
        }
        t->callback                        = callback;
        t->param                           = param;
        t->id                              = next_id++;
        const esp_timer_create_args_t args = {.callback = timer_due, .arg = t, .name = "sdl-timer"};
        if (esp_timer_create(&args, &t->timer) != ESP_OK) {
            t->timer = NULL;
            return 0;
        }
        esp_timer_start_once(t->timer, (uint64_t)interval * 1000);
        return t->id;
    }
    SDL_SetError("No free timer");
    return 0;
}

SDL_bool SDL_RemoveTimer(SDL_TimerID id)
{
    for (int i = 0; i < MAX_TIMERS; i++) {
        sdl_timer_t* t = &timers[i];
        if (t->timer != NULL && t->id == id) {
            esp_timer_handle_t h = t->timer;
            t->timer             = NULL;
            esp_timer_stop(h);
            esp_timer_delete(h);
            return SDL_TRUE;
        }
    }
    return SDL_FALSE;
}

// Strings

int SDL_strcasecmp(const char* a, const char* b)
{
    return strcasecmp(a, b);
}

int SDL_strncasecmp(const char* a, const char* b, size_t n)
{
    return strncasecmp(a, b, n);
}

char* SDL_strdup(const char* s)
{
    return strdup(s);
}

char* SDL_strupr(char* s)
{
    for (char* p = s; *p; p++) {
        *p = (char)toupper((unsigned char)*p);
    }
    return s;
}

char* SDL_strlwr(char* s)
{
    for (char* p = s; *p; p++) {
        *p = (char)tolower((unsigned char)*p);
    }
    return s;
}

char* SDL_itoa(int value, char* str, int radix)
{
    char         buf[36];
    char*        p   = buf + sizeof(buf) - 1;
    unsigned int v   = (value < 0 && radix == 10) ? (unsigned int)(-value) : (unsigned int)value;
    *p               = '\0';
    do {
        const int d = (int)(v % (unsigned)radix);
        *--p        = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        v /= (unsigned)radix;
    } while (v != 0);
    if (value < 0 && radix == 10) {
        *--p = '-';
    }
    strcpy(str, p);
    return str;
}

void SDL_free(void* mem)
{
    free(mem);
}

void* SDL_memset(void* dst, int c, size_t len)
{
    return memset(dst, c, len);
}

// The smallest rectangle around the points that are inside `clip`. What SDL
// does (src/video/SDL_rect_impl.h, zlib licence), written anew.
SDL_bool SDL_EnclosePoints(const SDL_Point* points, int count, const SDL_Rect* clip, SDL_Rect* result)
{
    int  x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool any = false;
    for (int i = 0; points != NULL && i < count; i++) {
        const int x = points[i].x, y = points[i].y;
        if (clip != NULL && (x < clip->x || x >= clip->x + clip->w || y < clip->y || y >= clip->y + clip->h)) {
            continue;
        }
        x0  = !any || x < x0 ? x : x0;
        y0  = !any || y < y0 ? y : y0;
        x1  = !any || x > x1 ? x : x1;
        y1  = !any || y > y1 ? y : y1;
        any = true;
    }
    if (any && result != NULL) {
        *result = (SDL_Rect){x0, y0, x1 - x0 + 1, y1 - y0 + 1};
    }
    return any ? SDL_TRUE : SDL_FALSE;
}

Uint32 SDL_RegisterEvents(int numevents)
{
    static Uint32 next = SDL_USEREVENT;
    const Uint32  first = next;
    next += (Uint32)numevents;
    return first;
}

// The engine calls this for each event of a game controller. There is none.
void SDL_AddEventWatch(SDL_EventFilter filter, void* userdata)
{
    (void)filter;
    (void)userdata;
}

void SDL_SetEventFilter(SDL_EventFilter filter, void* userdata)
{
    (void)filter;
    (void)userdata;
}

// A web page (the help keys).
int SDL_OpenURL(const char* url)
{
    (void)url;
    return SDL_SetError("No web browser");
}

// Files through SDL: only for screenshots, which this port has no format for.
SDL_RWops* SDL_RWFromFile(const char* file, const char* mode)
{
    (void)mode;
    SDL_SetError("No SDL_RWops for %s", file ? file : "");
    return NULL;
}

int SDL_RWclose(SDL_RWops* context)
{
    (void)context;
    return 0;
}

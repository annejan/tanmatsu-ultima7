// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Starts Exult on a task of its own and gives it a way out: leaving the game
// and the power button go back to the launcher. After tanmatsu-homm2's
// port/fh_tanmatsu.cpp (f7dba7e). It also has the badge's side of u7_sys.h
// that is not the picture (port/u7_picture.c).
//
// The engine finds everything below HOME, /sd/ultima7 here: exult.cfg, its
// own files in data/, and the games in blackgate/ and serpentisle/.

#include "u7_tanmatsu.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <streambuf>
#include <string>
#include <vector>

#include <sys/stat.h>

#include <SDL.h>

extern "C" {
#include "badge_hid_host.h" // has no C++ guard
}
#include "bsp/device.h"
#include "bsp/power.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_pm.h"
#include "esp_pthread.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "sdl2_tanmatsu.h"
#include "tpk_crashlog.h"
#include "tpk_display.h"
#include "tpk_profiler.h"
#include "tpk_sdlog.h"
#include "u7_files.h"
#include "u7_first_config.h"
#include "u7_script.h"
#include "u7_sys.h"
#include "u7_unwind.h"
#include "usb_mouse.h"

// exult.cc's main(), renamed in the build.
// The linker script's start of the unwind data.
extern "C" const char __eh_frame[];

extern int u7_engine_main( int argc, char * argv[] );

namespace
{
    const char TAG[] = "ultima7";

    // In PSRAM. The usecode interpreter and the map code call themselves.
    const uint32_t gameStackSize = 256 * 1024;
    // The engine's music thread (audio/midi_drivers/LowLevelMidiDriver.cpp).
    const size_t workerStackSize = 32 * 1024;
    // How long the game gets to stop after the power button.
    const uint32_t leaveTimeoutMs = 5000;

    TaskHandle_t gameHandle;
    TaskHandle_t leaveHandle;
    u7_fatal_fn showError;
    char errorText[600];

    // A failed allocation is logged at once, at most 5 lines a second.
    void allocFailed( size_t size, uint32_t caps, const char * function )
    {
        static int64_t windowUs;
        static int lines;
        const int64_t now = esp_timer_get_time();
        if ( now - windowUs > 1000000 ) {
            windowUs = now;
            lines = 0;
        }
        if ( ++lines > 5 ) {
            return;
        }
        ESP_LOGW( TAG, "Allocation of %u bytes (caps 0x%x) failed in %s; internal %u free, PSRAM %u free", (unsigned)size, (unsigned)caps,
                  function ? function : "?", (unsigned)heap_caps_get_free_size( MALLOC_CAP_INTERNAL ), (unsigned)heap_caps_get_free_size( MALLOC_CAP_SPIRAM ) );
    }

    // One C++ exception, in microseconds.
    unsigned throwCost()
    {
        const int64_t t = esp_timer_get_time();
        try {
            throw std::runtime_error( "a test" );
        }
        catch ( const std::exception & ) {
        }
        return static_cast<unsigned>( esp_timer_get_time() - t );
    }

    // Exult throws one for each file that it does not find.
    void startUnwindIndex()
    {
#ifdef U7_SCRIPT
        const unsigned before = throwCost();
#endif
        const int64_t t = esp_timer_get_time();
        const unsigned functions = u7_unwind_start( __eh_frame );
        u7_log( "Unwind index: %u functions in %u us", functions, static_cast<unsigned>( esp_timer_get_time() - t ) );
#ifdef U7_SCRIPT
        u7_log( "One exception: %u us before, %u us now", before, throwCost() );
#endif
    }

    void writeFirstSettings()
    {
        const char * path = U7_GAME_DIR "/exult.cfg";
        struct stat st;
        if ( stat( path, &st ) == 0 ) {
            return;
        }
        FILE * f = fopen( path, "w" );
        if ( f == nullptr ) {
            ESP_LOGW( TAG, "Could not write %s", path );
            return;
        }
        fprintf( f, u7_first_config, U7_GAME_DIR, U7_GAME_DIR, U7_GAME_DIR );
        fclose( f );
        ESP_LOGI( TAG, "Wrote %s", path );
    }

    // Collects a line and gives it to ESP_LOG, which the SD log follows.
    class LogBuffer final : public std::streambuf
    {
    protected:
        int_type overflow( const int_type c ) override
        {
            const std::scoped_lock<std::mutex> lock( _lock );
            if ( c == '\n' || _used == sizeof( _line ) - 1 ) {
                _line[_used] = '\0';
                if ( _used > 0 ) {
                    ESP_LOGI( "exult", "%s", _line );
                }
                _used = 0;
                if ( c == '\n' ) {
                    return c;
                }
            }
            if ( c != traits_type::eof() && c != '\r' ) {
                _line[_used++] = static_cast<char>( c );
            }
            return c;
        }

    private:
        std::mutex _lock;
        char _line[240];
        size_t _used{ 0 };
    };

    void stopWithError( const char * what );
#if defined( U7_RELEASE ) && defined( U7_SCRIPT )
    void writeScriptLines();
#endif

#ifdef U7_SCRIPT
    // A test: the first line of test/script.txt is "# args: --bg --nomenu".
    void readTest( std::vector<std::string> & args )
    {
        const char * path = U7_GAME_DIR "/test/script.txt";
        FILE * f = fopen( path, "r" );
        if ( f == nullptr ) {
            return;
        }
        char line[200] = "";
        if ( fgets( line, sizeof( line ), f ) != nullptr && strncmp( line, "# args:", 7 ) == 0 ) {
            for ( char * p = strtok( line + 7, " \r\n" ); p != nullptr; p = strtok( nullptr, " \r\n" ) ) {
                if ( strcmp( p, "film" ) != 0 ) { // a word for tools/host/run.py
                    args.emplace_back( p );
                }
            }
        }
        fclose( f );
        if ( u7_script_open( path, U7_GAME_DIR "/test" ) ) {
            ESP_LOGI( TAG, "Running the script %s", path );
        }
    }
#endif

    void gameTask( void * )
    {
        ESP_LOGI( TAG, "Starting Exult, files in %s", U7_GAME_DIR );
        tpk_sdlog_flush();

        // The engine's std::thread for the music: a stack in PSRAM, on the
        // second core. ESP-IDF keeps this setting for each task, so it is
        // made here, in the task that starts the thread.
        esp_pthread_cfg_t cfg = esp_pthread_get_default_config();
        cfg.stack_size = workerStackSize;
        cfg.stack_alloc_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
        cfg.pin_to_core = 1;
        cfg.prio = 6;
        cfg.inherit_cfg = true;
        esp_pthread_set_cfg( &cfg );

        static LogBuffer logBuffer;
        std::cerr.rdbuf( &logBuffer );
        std::cout.rdbuf( &logBuffer );
        std::clog.rdbuf( &logBuffer );

        std::vector<std::string> args = { "exult", "--nocrc", "-c", U7_GAME_DIR "/exult.cfg" };
#ifdef U7_SCRIPT
        readTest( args );
#endif
        std::vector<char *> argv;
        for ( auto & a : args ) {
            argv.push_back( a.data() );
        }
        argv.push_back( nullptr );

        int result = -1;
        try {
            result = u7_engine_main( static_cast<int>( args.size() ), argv.data() );
        }
        catch ( const std::exception & e ) {
            stopWithError( e.what() );
        }
        ESP_LOGI( TAG, "The game ended: %d", result );
        if ( result != 0 ) {
            stopWithError( errorText[0] != '\0' ? errorText : "The game stopped with an error." );
        }
        sdl2_tanmatsu_quit();
    }

#ifndef U7_RELEASE
    // Every few seconds: pictures shown, sound cost, free memory, the game's
    // stack. Free sizes only: walking the heap for the largest block made
    // the panel blink in tanmatsu-fallout.
    void heartbeatTask( void * )
    {
        uint32_t lastShown = 0;
        int64_t lastUs = esp_timer_get_time();
        for ( ;; ) {
            vTaskDelay( pdMS_TO_TICKS( 4000 ) );
            const int64_t now = esp_timer_get_time();
            tpk_display_stats_t shown;
            tpk_display_get_stats( &shown );
            const float secs = (float)( now - lastUs ) / 1e6f;
            ESP_LOGI( TAG, "alive: %.1f pictures/s shown; internal %u free, PSRAM %u free, least %u; game stack %u left",
                      (float)( shown.presented - lastShown ) / secs, (unsigned)heap_caps_get_free_size( MALLOC_CAP_INTERNAL ),
                      (unsigned)heap_caps_get_free_size( MALLOC_CAP_SPIRAM ), (unsigned)heap_caps_get_minimum_free_size( MALLOC_CAP_SPIRAM ),
                      gameHandle ? (unsigned)uxTaskGetStackHighWaterMark( gameHandle ) : 0u );
            lastShown = shown.presented;
            lastUs = now;
            tpk_sdlog_sync();
        }
    }
#endif

    // The power button: the game gets a quit request and asks the player.
    // A game that is loading or hangs does not get there: a second press
    // wakes this task, which then leaves at once.
    void leaveTask( void * )
    {
        const bool pressedAgain = ulTaskNotifyTake( pdTRUE, pdMS_TO_TICKS( leaveTimeoutMs ) ) != 0;
        if ( pressedAgain ) {
            sdl2_tanmatsu_quit();
        }
        // The game answered the request with its own question: let it be.
        leaveHandle = nullptr;
        vTaskDelete( nullptr );
    }
}

extern "C" void u7_tanmatsu_start( u7_fatal_fn fatal )
{
    showError = fatal;
#if CONFIG_PM_ENABLE
    // The sdkconfig turns on frequency scaling. The game wants full speed.
    static esp_pm_lock_handle_t pmLock;
    if ( esp_pm_lock_create( ESP_PM_CPU_FREQ_MAX, 0, "ultima7", &pmLock ) == ESP_OK ) {
        esp_pm_lock_acquire( pmLock );
    }
#endif
    heap_caps_register_failed_alloc_callback( allocFailed );
    // The engine keeps its map in very many small blocks. With the sdkconfig's
    // limit (64 bytes and less go to internal memory) they filled that before
    // the first picture, and the drivers got none: the first badge run
    // crashed there. All of malloc() is PSRAM from here on.
    heap_caps_malloc_extmem_enable( 0 );

    setenv( "HOME", U7_GAME_DIR, 1 );
    startUnwindIndex();
    u7_files_recover( U7_GAME_DIR ); // exult.cfg after a power cut
    writeFirstSettings();

    usb_mouse_start();

    const BaseType_t res
        = xTaskCreatePinnedToCoreWithCaps( gameTask, "u7-game", gameStackSize, nullptr, 5, &gameHandle, 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT );
    if ( res != pdPASS ) {
        ESP_LOGE( TAG, "Could not start the game task" );
        if ( showError != nullptr ) {
            showError( "Not enough memory to start the game." );
        }
        sdl2_tanmatsu_quit();
    }
#ifndef U7_RELEASE
    xTaskCreatePinnedToCore( heartbeatTask, "u7-heartbeat", 6144, nullptr, 2, nullptr, 1 );
    // The last minute before the quit, for port-kit/tools/profile_report.py.
    tpk_profiler_start( gameHandle, 0 );
#endif
    tpk_crashlog_watch();
}

namespace
{
    // The game cannot go on: show why, wait for a key, go to the launcher.
    void stopWithError( const char * what )
    {
        ESP_LOGE( TAG, "The engine stopped: %s", what );
        static std::atomic_flag once = ATOMIC_FLAG_INIT;
        if ( !once.test_and_set() && showError != nullptr ) {
            memmove( errorText, what, std::min( strlen( what ) + 1, sizeof( errorText ) ) );
            errorText[sizeof( errorText ) - 1] = '\0';
            // Lines of at most 44 characters for the error screen.
            int column = 0, lastSpace = -1;
            for ( int i = 0; errorText[i] != '\0'; ++i ) {
                if ( errorText[i] == '\n' ) {
                    column = 0;
                    lastSpace = -1;
                    continue;
                }
                if ( errorText[i] == ' ' ) {
                    lastSpace = i;
                }
                if ( ++column > 44 && lastSpace >= 0 ) {
                    errorText[lastSpace] = '\n';
                    column = i - lastSpace;
                    lastSpace = -1;
                }
            }
            tpk_crashlog_pause( true );
            tpk_sdlog_flush();
            u7_sound_stop();
            sdl2_video_stop();
            sdl2_events_stop();
            showError( errorText ); // waits for a key and goes to the launcher
        }
        sdl2_tanmatsu_quit();
    }
}

extern "C" void u7_error_text( const char * text )
{
    sdl2_tanmatsu_error_text( text );
}

extern "C" void sdl2_tanmatsu_error_text( const char * text )
{
    if ( text != nullptr ) {
        strlcpy( errorText, text, sizeof( errorText ) );
    }
}

extern "C" void sdl2_tanmatsu_leave( void )
{
    if ( leaveHandle != nullptr ) {
        ESP_LOGI( TAG, "Asked to leave again: leaving now" );
        xTaskNotifyGive( leaveHandle );
        return;
    }
    ESP_LOGI( TAG, "Asked to leave: the game gets a quit request" );
    SDL_Event ev;
    memset( &ev, 0, sizeof( ev ) );
    ev.type = SDL_QUIT;
    SDL_PushEvent( &ev );
    // 8 KB: the quit flushes files and stops USB on this stack.
    if ( xTaskCreatePinnedToCore( leaveTask, "u7-leave", 8192, nullptr, 7, &leaveHandle, 1 ) != pdPASS ) {
        leaveHandle = nullptr;
    }
}

extern "C" void sdl2_tanmatsu_quit( void )
{
    // The game that stops and the power button can both get here.
    static std::atomic_flag quitting = ATOMIC_FLAG_INIT;
    if ( quitting.test_and_set() ) {
        for ( ;; ) {
            vTaskDelay( portMAX_DELAY );
        }
    }
    tpk_crashlog_pause( true );
    ESP_LOGI( TAG, "Quitting to the launcher" );
#if defined( U7_RELEASE ) && defined( U7_SCRIPT )
    writeScriptLines();
#endif
#ifndef U7_RELEASE
    tpk_profiler_stop( U7_GAME_DIR "/ultima7-profile.bin" );
#endif
    // Nothing may keep running that could hold the badge on a blank screen:
    // the sound, the last picture, USB.
    u7_sound_stop();
    sdl2_video_stop();
    sdl2_events_stop();
    if ( badge_hid_deinit() == ESP_OK ) {
        bsp_power_set_usb_host_boost_enabled( false );
    }
    tpk_sdlog_flush();
    tpk_sdlog_stop();
    bsp_device_restart_to_launcher();
    for ( ;; ) {
        vTaskDelay( portMAX_DELAY );
    }
}

// exit() from anywhere in the engine goes back to the launcher.
extern "C" void __wrap_exit( int status )
{
    ESP_LOGI( TAG, "exit(%d)", status );
    if ( status != 0 ) {
        stopWithError( errorText[0] != '\0' ? errorText : "The game stopped with an error." );
    }
    sdl2_tanmatsu_quit();
    for ( ;; ) {
    }
}

// The badge's side of u7_sys.h.

// The release build has no log. With SCRIPT=1 the script's lines are kept in
// memory and go to the card at each MARK, so that writing them is not in the
// numbers in between.
#if defined( U7_RELEASE ) && defined( U7_SCRIPT )
#define U7_LINES
namespace
{
    std::mutex linesLock;
    std::string lines;

    void writeScriptLines()
    {
        const std::lock_guard<std::mutex> hold( linesLock );
        static bool first = true;
        FILE * f = fopen( U7_GAME_DIR "/ultima7-log.txt", first ? "w" : "a" );
        if ( f != nullptr ) {
            fwrite( lines.data(), 1, lines.size(), f );
            fclose( f );
            first = false;
            lines.clear();
        }
    }

    void keepLine( const char * line )
    {
        {
            const std::lock_guard<std::mutex> hold( linesLock );
            lines += line;
            lines += '\n';
        }
        if ( strncmp( line, "MARK", 4 ) == 0 ) {
            writeScriptLines();
        }
    }
}
#endif

extern "C" void u7_log( const char * format, ... )
{
    char line[240];
    va_list ap;
    va_start( ap, format );
    vsnprintf( line, sizeof( line ), format, ap );
    va_end( ap );
    ESP_LOGI( TAG, "%s", line );
#ifdef U7_LINES
    keepLine( line );
#endif
}

extern "C" double u7_cost( void )
{
    return esp_timer_get_time() / 1000.0;
}

extern "C" void u7_heap( size_t * used, size_t * peak, bool peak_reset )
{
    (void)peak_reset; // the heap keeps one lowest value
    const size_t total = heap_caps_get_total_size( MALLOC_CAP_SPIRAM );
    *used = total - heap_caps_get_free_size( MALLOC_CAP_SPIRAM );
    *peak = total - heap_caps_get_minimum_free_size( MALLOC_CAP_SPIRAM );
}

extern "C" void * u7_card_buffer( size_t size )
{
    return heap_caps_aligned_alloc( 64, size, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA );
}

extern "C" void * u7_spare_memory( size_t size )
{
    // The game used 15 MB at most in the tests and goes on growing while the
    // player goes to new places.
    const size_t keep = 8 * 1024 * 1024;
    return heap_caps_get_free_size( MALLOC_CAP_SPIRAM ) > size + keep ? heap_caps_malloc( size, MALLOC_CAP_SPIRAM ) : nullptr;
}

extern "C" bool u7_memory_low( void )
{
    return heap_caps_get_free_size( MALLOC_CAP_SPIRAM ) < 4 * 1024 * 1024;
}

namespace
{
    struct Work
    {
        void ( *work )( void * );
        void * arg;
    };

    void besideTask( void * arg )
    {
        const Work w = *static_cast<Work *>( arg );
        delete static_cast<Work *>( arg );
        w.work( w.arg );
        vTaskDeleteWithCaps( nullptr );
    }
}

// Below the sound and the panel, which are on this core too.
extern "C" bool u7_run_beside( void ( *work )( void * ), void * arg )
{
    Work * w = new Work{ work, arg };
    if ( xTaskCreatePinnedToCoreWithCaps( besideTask, "u7-beside", 8192, w, 2, nullptr, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT ) == pdPASS ) {
        return true;
    }
    delete w;
    return false;
}

extern "C" void u7_leave( void )
{
    sdl2_tanmatsu_quit();
}

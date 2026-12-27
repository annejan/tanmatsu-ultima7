// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Ultima VII (Exult) for the Tanmatsu: brings up the badge, reports a crash
// of the previous run, finds the game data on the SD card and hands over to
// the game (components/exult). From tanmatsu-homm2's main.c (f7dba7e), which
// comes from tanmatsu-julius and tanmatsu-dethrace.
//
// The order is the port kit's (examples/minimal/main/main.c): the crash
// record first, then the SD log, the build stamp and the report. A run after
// a crash only reports it and goes back to the launcher. The screens are
// tanmatsu-shadowwarrior's (main/main.c, 11e5f4c): a message closes on a key
// press only.

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "bsp/device.h"
#include "bsp/display.h"
#include "bsp/input.h"
#include "bsp/storage.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "u7_tanmatsu.h"
#include "nvs_flash.h"
#include "pax_fonts.h"
#include "pax_gfx.h"
#include "pax_text.h"
#include "tpk_crashlog.h"
#include "tpk_sdlog.h"

static const char TAG[] = "main";

// The player's own copy of one of the games, or of both.
#define DATA_HELP                                                 \
    "Copy the folder STATIC of Ultima VII to the SD card:\n\n"    \
    "The Black Gate: " U7_FOLDER "/blackgate/STATIC\n"            \
    "Serpent Isle:   " U7_FOLDER "/serpentisle/STATIC\n\n"        \
    "One of the two is enough. The GOG release works."

// Exult keeps up to 34 files open (SCOUT.md); port/u7_files.cc needs fewer.
#define SD_MAX_FILES 24

// A picture as large as the panel, turned the way the panel is, with the
// title on it. Only before the game owns the display.
static bool screen_begin(pax_buf_t* fb, size_t* h_res, size_t* v_res) {
    bsp_display_color_format_t format = 0;
    bsp_display_endianness_t   endian = 0;
    if (bsp_display_get_parameters(h_res, v_res, &format, &endian) != ESP_OK) {
        return false;
    }
    pax_buf_init(fb, NULL, *h_res, *v_res, PAX_BUF_16_565RGB);
    pax_buf_reversed(fb, endian == BSP_DISPLAY_ENDIAN_BIG);
    switch (bsp_display_get_default_rotation()) {
        case BSP_DISPLAY_ROTATION_90:
            pax_buf_set_orientation(fb, PAX_O_ROT_CCW);
            break;
        case BSP_DISPLAY_ROTATION_180:
            pax_buf_set_orientation(fb, PAX_O_ROT_HALF);
            break;
        case BSP_DISPLAY_ROTATION_270:
            pax_buf_set_orientation(fb, PAX_O_ROT_CW);
            break;
        default:
            break;
    }
    pax_background(fb, 0xFF000000);
    pax_draw_text(fb, 0xFFD0A040, pax_font_sky_mono, 24, 48, 40, "Ultima VII (Exult)");
    return true;
}

static void screen_end(pax_buf_t* fb, size_t h_res, size_t v_res, const char* footer) {
    pax_draw_text(fb, 0xFFA0A0A0, pax_font_sky_mono, 16, 48, pax_buf_get_height(fb) - 56, footer);
    bsp_display_blit(0, 0, h_res, v_res, pax_buf_get_pixels(fb));
    bsp_display_wait(UINT32_MAX);
    pax_buf_destroy(fb);
}

static void show_screen(const char* message, const char* footer) {
    pax_buf_t fb    = {0};
    size_t    h_res = 0, v_res = 0;
    if (screen_begin(&fb, &h_res, &v_res)) {
        pax_draw_text(&fb, 0xFFFFFFFF, pax_font_sky_mono, 16, 48, 80, message);
        screen_end(&fb, h_res, v_res, footer);
    }
}

// How long an error stays on the screen when nobody presses a key.
#ifdef U7_RELEASE
#define FATAL_SECONDS 120
#else
#define FATAL_SECONDS 20  // a test with nobody at the badge
#endif

// Shows a message until a key goes down or the time is over, then returns to
// the launcher.
static void fatal_message(const char* message) {
    ESP_LOGE(TAG, "%s", message);
    tpk_sdlog_flush();
    show_screen(message, "Press any key to return to the launcher");
    QueueHandle_t queue = NULL;
    if (bsp_input_get_queue(&queue) == ESP_OK) {
        // A key that was down when the game stopped is released about now:
        // that is not an answer. A mouse sends no scancodes.
        vTaskDelay(pdMS_TO_TICKS(500));
        xQueueReset(queue);
        bsp_input_event_t event;
        const TickType_t  start = xTaskGetTickCount();
        const TickType_t  limit = pdMS_TO_TICKS(FATAL_SECONDS * 1000);
        TickType_t        gone;
        while ((gone = xTaskGetTickCount() - start) < limit && xQueueReceive(queue, &event, limit - gone) == pdTRUE) {
            if (event.type == INPUT_EVENT_TYPE_SCANCODE &&
                (event.args_scancode.scancode & BSP_INPUT_SCANCODE_RELEASE_MODIFIER) == 0) {
                break;
            }
        }
    }
    tpk_sdlog_stop();
    bsp_device_restart_to_launcher();
}

// The BSP owns the SD card. A card that was busy in the launcher a moment ago
// can need a second try.
static esp_err_t mount_sd_card(void) {
    esp_err_t err = ESP_FAIL;
    for (int attempt = 0; attempt < 3; attempt++) {
        err = bsp_storage_mount_advanced(BSP_STORAGE_TYPE_SDCARD, U7_SD_MOUNT, SD_MAX_FILES, false);
        if (err == ESP_OK) {
            return ESP_OK;
        }
        ESP_LOGW(TAG, "SD mount attempt %d failed: %s", attempt + 1, esp_err_to_name(err));
        vTaskDelay(pdMS_TO_TICKS(300));
    }
    return err;
}

static bool exists(const char* path) {
    struct stat st;
    return stat(path, &st) == 0;
}

void app_main(void) {
    const bool crashed = tpk_crashlog_pending();

    // Never erase NVS here: the launcher's settings (WiFi) live in it.
    nvs_flash_init();

    const bsp_configuration_t bsp_configuration = {
        .display =
            {
                .requested_color_format = BSP_DISPLAY_COLOR_FORMAT_16_565RGB,
                .num_fbs                = 2,  // the PPA draws into one while the other is on screen
            },
    };
    esp_err_t res = bsp_device_initialize(&bsp_configuration);
    if (res != ESP_OK) {
        ESP_LOGE(TAG, "Failed to initialize the BSP: %s", esp_err_to_name(res));
        bsp_device_restart_to_launcher();
        return;
    }

    if (mount_sd_card() != ESP_OK) {
        if (crashed) {
            bsp_device_restart_to_launcher();
        }
        fatal_message("No SD card found.\n\n" DATA_HELP);
        return;
    }

    mkdir(U7_GAME_DIR, 0777);
#ifndef U7_RELEASE
    // No serial console on the Tanmatsu: the log goes to the card.
    tpk_sdlog_start(U7_GAME_DIR "/ultima7-log.txt", U7_GAME_DIR "/ultima7-log.old.txt");
#endif
    esp_log_level_set("BADGE_HID_HOST", ESP_LOG_WARN);

    // The build stamp changes at every link: it names the build of this log.
    const esp_app_desc_t* app = esp_app_get_description();
    char                  elf[17];
    esp_app_get_elf_sha256(elf, sizeof(elf));
    ESP_LOGI(TAG, "Ultima VII for Tanmatsu %s, ELF %s", app->version, elf);

    // A crash early in start-up must not take its own report with it.
    tpk_crashlog_report();
    tpk_crashlog_report_stall();
    tpk_sdlog_flush();
    if (crashed) {
        // This run only reports the crash of the previous one.
        tpk_sdlog_stop();
        bsp_device_restart_to_launcher();
        return;
    }

    // FAT does not tell upper case from lower case: one name finds both.
    if (!exists(U7_GAME_DIR "/blackgate/static/initgame.dat") &&
        !exists(U7_GAME_DIR "/serpentisle/static/initgame.dat")) {
        fatal_message("Game data not found.\n\n" DATA_HELP);
        return;
    }
    if (!exists(U7_GAME_DIR "/data/exult.flx") || !exists(U7_GAME_DIR "/data/exult_bg.flx") ||
        !exists(U7_GAME_DIR "/data/exult_si.flx")) {
        fatal_message("A file of Exult is missing from " U7_FOLDER "/data:\nexult.flx, exult_bg.flx or exult_si.flx.\n\n"
                      "They are files of Exult 1.12.1, and are not in\n"
                      "this app. The README of the app says where to\n"
                      "get them: github.com/annejan/tanmatsu-ultima7");
        return;
    }

    show_screen("Loading...", "Power button: leave the game");
    tpk_sdlog_flush();
    u7_tanmatsu_start(fatal_message);
}

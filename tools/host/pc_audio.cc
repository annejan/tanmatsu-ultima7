// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// The port kit's tpk_audio.h on the PC, for tests: a thread asks for blocks
// in real time, as the codec does, and writes them to sound.wav in the run's
// folder.

#include "tpk_audio.h"

#include <signal.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

static std::atomic<bool> running{false};
static std::thread       task;

static void wav_header(FILE* f, uint32_t bytes) {
	const uint32_t rate   = TPK_AUDIO_SAMPLE_RATE;
	uint32_t       h[11] = {0x46464952, bytes + 36, 0x45564157, 0x20746d66, 16, 0x00020001, rate, rate * 4, 0x00100004, 0x61746164, bytes};
	fseek(f, 0, SEEK_SET);
	fwrite(h, 1, sizeof(h), f);
	fseek(f, 0, SEEK_END);
	fflush(f);
}

esp_err_t tpk_audio_start(tpk_audio_fill_cb_t fill) {
	const char* out = getenv("U7_OUT");
	FILE*       f   = fopen((std::string(out ? out : ".") + "/sound.wav").c_str(), "wb");
	if (!f) {
		return ESP_FAIL;
	}
	wav_header(f, 0);
	running = true;
	task    = std::thread([fill, f] {
		sigset_t prof;    // U7_PROFILE is about the game's thread
		sigemptyset(&prof);
		sigaddset(&prof, SIGPROF);
		pthread_sigmask(SIG_BLOCK, &prof, nullptr);
		static int16_t block[512 * 2];
		uint32_t       bytes = 0;
		auto           next  = std::chrono::steady_clock::now();
		while (running) {
			fill(block, 512);
			fwrite(block, 1, sizeof(block), f);
			bytes += sizeof(block);
			if (bytes % (sizeof(block) * 32) == 0) {
				wav_header(f, bytes);
			}
			next += std::chrono::microseconds(512 * 1000000LL / TPK_AUDIO_SAMPLE_RATE);
			std::this_thread::sleep_until(next);
		}
		wav_header(f, bytes);
		fclose(f);
	});
	return ESP_OK;
}

void tpk_audio_stop(void) {
	running = false;
	if (task.joinable()) {
		task.join();
	}
}

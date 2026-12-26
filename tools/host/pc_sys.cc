// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The PC side of port/u7_sys.h, for tests: nothing on a screen, the heap
// counted, and the cost of the work in millions of instructions of the
// calling thread (perf_event_open).

#include "u7_script.h"
#include "u7_sys.h"

#include <linux/perf_event.h>
#include <malloc.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

extern int u7_engine_main(int argc, char* argv[]);

static std::atomic<long> heap_now{0}, heap_peak{0};
static unsigned long long pictures, pixels, palettes;

extern "C" {
void* __real_malloc(size_t);
void* __real_calloc(size_t, size_t);
void* __real_realloc(void*, size_t);
void  __real_free(void*);

static void* added(void* p) {
	if (p) {
		const long now = heap_now += malloc_usable_size(p) + 8;
		long       old = heap_peak;
		while (now > old && !heap_peak.compare_exchange_weak(old, now)) {}
	}
	return p;
}

static void removed(void* p) {
	if (p) {
		heap_now -= malloc_usable_size(p) + 8;
	}
}

void* __wrap_malloc(size_t n) {
	return added(__real_malloc(n));
}

void* __wrap_calloc(size_t a, size_t b) {
	return added(__real_calloc(a, b));
}

void* __wrap_realloc(void* p, size_t n) {
	removed(p);
	return added(__real_realloc(p, n));
}

void __wrap_free(void* p) {
	removed(p);
	__real_free(p);
}

void u7_heap(size_t* used, size_t* peak, bool peak_reset) {
	*used = heap_now;
	*peak = heap_peak;
	if (peak_reset) {
		heap_peak = heap_now.load();
	}
}

double u7_cost(void) {
	static thread_local int fd = -2;
	if (fd == -2) {
		perf_event_attr a{};
		a.type           = PERF_TYPE_HARDWARE;
		a.size           = sizeof a;
		a.config         = PERF_COUNT_HW_INSTRUCTIONS;
		a.exclude_kernel = 1;
		a.exclude_hv     = 1;
		fd               = syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
	}
	unsigned long long v = 0;
	return read(fd, &v, sizeof v) == sizeof v ? v / 1e6 : 0;
}

void u7_log(const char* format, ...) {
	va_list ap;
	va_start(ap, format);
	vprintf(format, ap);
	va_end(ap);
	putchar('\n');
	fflush(stdout);
}

bool u7_picture_size(int w, int h) {
	u7_log("Picture %dx%d", w, h);
	return true;
}

// The conversion that the badge does, so that a wrong rectangle is an error
// here too.
void u7_picture_show(const uint8_t* bits, int pitch, const uint8_t* rgb, bool new_palette, int x, int y, int w, int h) {
	if (x < 0 || y < 0 || w <= 0 || h <= 0 || x + w > pitch) {
		u7_log("FAILED: picture part %d,%d %dx%d of pitch %d", x, y, w, h, pitch);
		abort();
	}
	static volatile unsigned sum;
	unsigned                 s = 0;
	for (int i = 0; i < h; i++) {
		for (int k = 0; k < w; k++) {
			s += rgb[3 * bits[(y + i) * pitch + x + k]];
		}
	}
	sum = s;
	pictures++;
	pixels += static_cast<unsigned long long>(w) * h;
	palettes += new_palette;
}

void* u7_card_buffer(size_t size) {
	return malloc(size);
}

void u7_leave(void) {
	u7_log("PICTURES %llu, %llu with a new palette, %llu pixels each", pictures, palettes, pictures ? pixels / pictures : 0);
	_exit(0);
}
}

int main(int argc, char* argv[]) {
	u7_cost();
	const char* s = getenv("U7_SCRIPT_FILE");
	const char* o = getenv("U7_OUT");
	if (s && !u7_script_open(s, o ? o : ".")) {
		u7_log("No script %s", s);
		return 1;
	}
	return u7_engine_main(argc, argv);
}

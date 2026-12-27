// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The PC side of port/u7_sys.h, for tests: nothing on a screen, the heap
// counted, and the cost of the work in millions of instructions of the
// calling thread (perf_event_open).

#include "u7_script.h"
#include "u7_sys.h"

#include <linux/perf_event.h>
#include <signal.h>
#include <malloc.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <ucontext.h>
#include <unistd.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <thread>

extern int u7_engine_main(int argc, char* argv[]);
static void prof_write();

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
	// U7_FILM=<folder>: each picture that is shown, at most one in U7_FILM_MS (250) ms.
	static const char* film = getenv("U7_FILM");
	static timespec    then;
	static const int   film_ms = getenv("U7_FILM_MS") ? atoi(getenv("U7_FILM_MS")) : 250;
	timespec           now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	if (film && (now.tv_sec - then.tv_sec) * 1000 + (now.tv_nsec - then.tv_nsec) / 1000000 >= film_ms) {
		then = now;
		char name[300];
		snprintf(name, sizeof(name), "%s/f%05llu.ppm", film, pictures);
		if (FILE* f = fopen(name, "wb")) {
			fprintf(f, "P6 %d %d 255\n", w, h);
			for (int i = 0; i < h; i++) {
				for (int k = 0; k < w; k++) {
					fwrite(rgb + 3 * bits[(y + i) * pitch + x + k], 1, 3, f);
				}
			}
			fclose(f);
		}
	}
	pictures++;
	pixels += static_cast<unsigned long long>(w) * h;
	palettes += new_palette;
}

void* u7_card_buffer(size_t size) {
	return malloc(size);
}

void* u7_spare_memory(size_t size) {
	return getenv("U7_NO_SPARE") ? nullptr : malloc(size);
}

// U7_LOW_AFTER=N: memory is low from the Nth question on.
bool u7_memory_low(void) {
	static int  asked = 0;
	const char* after = getenv("U7_LOW_AFTER");
	return after && ++asked >= atoi(after);
}

bool u7_run_beside(void (*work)(void*), void* arg) {
	std::thread(work, arg).detach();
	return true;
}

void u7_error_text(const char* text) {
	u7_log("ERROR SCREEN: %s", text);
}

void u7_leave(void) {
	if (getenv("U7_PROFILE")) {
		prof_write();
	}
	u7_log("PICTURES %llu, %llu with a new palette, %llu pixels each", pictures, palettes, pictures ? pixels / pictures : 0);
	_exit(0);
}
}

// U7_PROFILE=<file>: where the time goes, a stack each millisecond of work
// (tools/host/profile.py reads it).
static void* samples[60000][14];
static int   nsamples;

// Follows the frame pointers (-fno-omit-frame-pointer in build.py): glibc's
// backtrace() crashes in a signal here.
static void on_prof(int, siginfo_t*, void* context) {
	if (nsamples < 60000) {
		const auto* r  = static_cast<ucontext_t*>(context)->uc_mcontext.gregs;
		void**      to = samples[nsamples++];
		*to++          = reinterpret_cast<void*>(r[REG_EIP]);
		const auto low = static_cast<uintptr_t>(r[REG_ESP]);
		auto       fp  = static_cast<uintptr_t>(r[REG_EBP]);
		for (int i = 1; i < 14 && fp >= low && fp < low + 1000000 && !(fp & 3); i++) {
			const auto* f = reinterpret_cast<uintptr_t*>(fp);
			if (f[1] < 0x1000) {
				break;
			}
			*to++ = reinterpret_cast<void*>(f[1]);
			if (f[0] <= fp) {
				break;
			}
			fp = f[0];
		}
	}
}

// Exceptions thrown so far. One cost 30 ms on the badge before port/u7_unwind.c.
static std::atomic<unsigned> throws{0};
extern "C" void              __real___cxa_throw(void*, void*, void (*)(void*)) __attribute__((noreturn));
extern "C" void __attribute__((noreturn)) __wrap___cxa_throw(void* e, void* type, void (*end)(void*)) {
	throws++;
	__real___cxa_throw(e, type, end);
}

unsigned u7_throws() {
	return throws;
}

// U7_PROFILE_LONG=1: only the turns of the main loop that took long.
void u7_profile_long(bool keep) {
	static const bool wanted = getenv("U7_PROFILE_LONG") != nullptr;
	static int        from   = 0;
	if (wanted && !keep) {
		nsamples = from;
	}
	from = nsamples;
}

static void prof_write() {
	const itimerval off{};
	setitimer(ITIMER_PROF, &off, nullptr);
	FILE* f = fopen(getenv("U7_PROFILE"), "w");
	for (int i = 0; f && i < nsamples; i++) {
		for (void* p : samples[i]) {
			fprintf(f, "%p ", p);
		}
		fprintf(f, "\n");
	}
	if (f) {
		fclose(f);
	}
}

static void prof_start() {
	struct sigaction a{};
	a.sa_sigaction = on_prof;
	a.sa_flags     = SA_SIGINFO | SA_RESTART;
	sigaction(SIGPROF, &a, nullptr);
	itimerval t{};
	t.it_interval.tv_usec = t.it_value.tv_usec = 1000;
	setitimer(ITIMER_PROF, &t, nullptr);
}

int main(int argc, char* argv[]) {
	u7_cost();
	const char* s = getenv("U7_SCRIPT_FILE");
	const char* o = getenv("U7_OUT");
	if (s && !u7_script_open(s, o ? o : ".")) {
		u7_log("No script %s", s);
		return 1;
	}
	if (getenv("U7_PROFILE")) {
		prof_start();
	}
	return u7_engine_main(argc, argv);
}

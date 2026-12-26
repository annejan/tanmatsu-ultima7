// SPDX-License-Identifier: GPL-2.0-or-later
// Scout tool, not port code: a scripted, headless run of Exult that counts host
// instructions (perf_event_open) and the engine's own heap. Linked into the PC build
// with -Wl,--wrap=malloc,... and -static-libstdc++, so SDL and X11 are not counted.
#include "scout_hook.h"

#include "actors.h"
#include "gameclk.h"
#include "gamewin.h"
#include "gamemap.h"
#include "ibuf8.h"
#include "iwin8.h"
#include "palette.h"

#include <SDL.h>
#include <algorithm>
#include <atomic>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <execinfo.h>
#include <linux/perf_event.h>
#include <malloc.h>
#include <signal.h>
#include <string>
#include <sys/time.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>

// ---- heap ----
static std::atomic<long> cur{0}, peak{0}, blocks{0};
static std::atomic<long> limit_dump{0};
extern "C" {
void* __real_malloc(size_t);
void* __real_calloc(size_t, size_t);
void* __real_realloc(void*, size_t);
void  __real_free(void*);
}

// Table of live blocks by call site: open addressing on the pointer.
struct Live {
	void*    p;
	unsigned n;
	void*    pc[4];
};

static Live*            live = nullptr;
static const unsigned   NLIVE = 1u << 21;
static bool             want_sites = false;
static thread_local int inside = 0;
static std::atomic_flag lk = ATOMIC_FLAG_INIT;

static void site_add(void* p, unsigned n) {
	if (!want_sites || inside || !p) {
		return;
	}
	inside = 1;
	void* bt[8];
	int   c = backtrace(bt, 8);
	while (lk.test_and_set()) {}
	if (!live) {
		live = static_cast<Live*>(__real_calloc(NLIVE, sizeof(Live)));
	}
	unsigned h = (reinterpret_cast<unsigned long>(p) >> 3) * 2654435761u % NLIVE;
	while (live[h].p && live[h].p != reinterpret_cast<void*>(1)) {
		h = (h + 1) % NLIVE;
	}
	live[h] = Live{p, n, {}};
	for (int i = 0; i < 4 && i + 2 < c; i++) {
		live[h].pc[i] = bt[i + 2];
	}
	lk.clear();
	inside = 0;
}

static void site_del(void* p) {
	if (!live || inside) {
		return;
	}
	while (lk.test_and_set()) {}
	unsigned h = (reinterpret_cast<unsigned long>(p) >> 3) * 2654435761u % NLIVE;
	while (live[h].p) {
		if (live[h].p == p) {
			live[h].p = reinterpret_cast<void*>(1);
			live[h].n = 0;
			break;
		}
		h = (h + 1) % NLIVE;
	}
	lk.clear();
}

static void* added(void* p) {
	if (p) {
		const long n = malloc_usable_size(p) + 8;
		const long c = cur += n;
		++blocks;
		long o = peak;
		while (c > o && !peak.compare_exchange_weak(o, c)) {}
		site_add(p, n);
	}
	return p;
}

static void removed(void* p) {
	if (p) {
		cur -= malloc_usable_size(p) + 8;
		--blocks;
		site_del(p);
	}
}

extern "C" {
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
}

static void dump_sites(const char* name) {
	FILE* f = fopen(name, "w");
	for (unsigned i = 0; live && i < NLIVE; i++) {
		if (live[i].n) {
			fprintf(f, "%u %p %p %p %p\n", live[i].n, live[i].pc[0], live[i].pc[1], live[i].pc[2], live[i].pc[3]);
		}
	}
	fclose(f);
}

// ---- instructions ----
static int open_counter() {
	perf_event_attr a{};
	a.type           = PERF_TYPE_HARDWARE;
	a.size           = sizeof a;
	a.config         = PERF_COUNT_HW_INSTRUCTIONS;
	a.exclude_kernel = 1;
	a.exclude_hv     = 1;
	return syscall(SYS_perf_event_open, &a, 0, -1, -1, 0);
}

static int main_fd = open_counter();    // Opened before main(): counts the start too.

static unsigned long long insns() {
	static thread_local int fd = gettid() == getpid() ? main_fd : open_counter();
	unsigned long long      v  = 0;
	if (read(fd, &v, sizeof v) != sizeof v) {
		return 0;
	}
	return v;
}

// ---- a sampling profiler: 1 sample a millisecond of CPU time of the process ----
static void*           samples[40000][10];
static std::atomic_int nsamples{0};

static void on_prof(int) {
	inside      = 1;
	const int i = nsamples++;
	if (i < 40000) {
		void*     bt[12];
		const int c = backtrace(bt, 12);
		for (int k = 2; k < c; k++) {
			samples[i][k - 2] = bt[k];
		}
	}
	inside = 0;
}

static void prof(bool on) {
	void* bt[2];
	backtrace(bt, 2);
	signal(SIGPROF, on_prof);
	itimerval t{};
	t.it_interval.tv_usec = t.it_value.tv_usec = on ? 1000 : 0;
	setitimer(ITIMER_PROF, &t, nullptr);
}

static void prof_dump(const char* name) {
	prof(false);
	FILE* f = fopen(name, "w");
	for (int i = 0; i < nsamples && i < 40000; i++) {
		fprintf(f, "1");
		for (void* p : samples[i]) {
			fprintf(f, " %p", p);
		}
		fprintf(f, "\n");
	}
	fclose(f);
	nsamples = 0;
	memset(samples, 0, sizeof samples);
}

static bool prof_at_start = getenv("SCOUT_PROF") ? (prof(true), true) : false;

struct Bucket {
	const char*        name;
	unsigned long long sum, max;
	unsigned           n;

	void add(unsigned long long v) {
		sum += v;
		max = std::max(max, v);
		n++;
	}
};

static Bucket             tick{"tick", 0, 0, 0}, paint{"paint", 0, 0, 0}, shown{"show", 0, 0, 0}, full{"full", 0, 0, 0}, audio{"audio", 0, 0, 0};
static unsigned           loops = 0;
static unsigned long long worst10 = 0;
static unsigned long long at;
static unsigned           t0 = 0;
static FILE*              script = nullptr;
static bool               started = false;
static unsigned           until = 0;
static int                wx = 0, wy = 0, wspeed = 125;
static std::string        outdir;

namespace Scout {
void audio_begin();
static thread_local unsigned long long abegin;

void audio_begin() {
	abegin = insns();
}

void audio_end() {
	audio.add(insns() - abegin);
}

static void shot(const char* name) {
	auto*                gwin = Game_window::get_instance();
	auto*                win  = gwin->get_win();
	const int            w = win->get_game_width(), h = win->get_game_height();
	const unsigned char* bits = win->get_ib8()->get_bits();
	const int            lw   = win->get_ib8()->get_line_width();
	const unsigned char* pal  = win->get_palette();
	FILE* f = fopen((outdir + "/" + name + ".ppm").c_str(), "wb");
	fprintf(f, "P6 %d %d 255\n", w, h);
	for (int y = 0; y < h; y++) {
		for (int x = 0; x < w; x++) {
			fwrite(pal + 3 * bits[y * lw + x], 1, 3, f);
		}
	}
	fclose(f);
}

static void report(const char* name) {
	const unsigned ms = SDL_GetTicks() - t0;
	auto*          gwin = Game_window::get_instance();
	const auto     t    = gwin->get_main_actor()->get_tile();
	printf("MARK %-16s ms %u loops %u heap %ld peak %ld blocks %ld at %d,%d,%d hour %d\n", name, ms, loops, cur.load(),
		   peak.load(), blocks.load(), t.tx, t.ty, t.tz, gwin->get_clock()->get_hour());
	for (Bucket* b : {&tick, &paint, &shown, &full, &audio}) {
		if (b->n) {
			printf("  %-6s n %6u  mean %10.4f M  max %10.4f M  a second %8.2f M\n", b->name, b->n, b->sum / 1e6 / b->n,
				   b->max / 1e6, b->sum / 1e6 / (ms ? ms : 1) * 1000);
		}
		b->sum = b->max = 0;
		b->n            = 0;
	}
	fflush(stdout);
	loops = 0;
	peak  = cur.load();
	t0    = SDL_GetTicks();
}

static void run_script() {
	auto* gwin = Game_window::get_instance();
	char  line[256];
	while (SDL_GetTicks() >= until) {
		wx = wy = 0;
		if (!fgets(line, sizeof line, script)) {
			report("end");
			_exit(0);
		}
		char cmd[64] = "", s[200] = "";
		int  a = 0, b = 0, c = 0, d = 0;
		if (sscanf(line, "%63s", cmd) != 1 || cmd[0] == '#') {
			continue;
		}
		const std::string k = cmd;
		const char*       r = line + strlen(cmd);
		if (k == "wait") {
			sscanf(r, "%d", &a);
			until = SDL_GetTicks() + a;
		} else if (k == "walk") {    // dx dy (pixels from the middle) ms speed
			d = 125;
			sscanf(r, "%d %d %d %d", &wx, &wy, &a, &d);
			wspeed = d;
			until  = SDL_GetTicks() + a;
		} else if (k == "tp") {
			sscanf(r, "%d %d %d", &a, &b, &c);
			gwin->teleport_party(Tile_coord(a, b, c), true);
			gwin->paint();
		} else if (k == "mark") {
			sscanf(r, "%199s", s);
			report(s);
		} else if (k == "shot") {
			sscanf(r, "%199s", s);
			shot(s);
		} else if (k == "full") {
			sscanf(r, "%d", &a);
			for (int i = 0; i < a; i++) {
				const auto v = insns();
				gwin->set_all_dirty();
				gwin->paint_dirty();
				full.add(insns() - v);
			}
		} else if (k == "hour") {
			sscanf(r, "%d", &a);
			gwin->get_clock()->set_hour(a);
			gwin->get_clock()->set_palette();
		} else if (k == "sites") {
			sscanf(r, "%199s", s);
			dump_sites((outdir + "/" + s + ".sites").c_str());
		} else if (k == "prof") {
			prof(true);
		} else if (k == "profdump") {
			sscanf(r, "%199s", s);
			prof_dump((outdir + "/" + s + ".prof").c_str());
		} else if (k == "save") {
			sscanf(r, "%d", &a);
			const auto v = insns();
			const auto t = SDL_GetTicks();
			gwin->write();
			gwin->save_gamedat(a, "scout");
			printf("SAVE %.1f M, %u ms\n", (insns() - v) / 1e6, SDL_GetTicks() - t);
		} else if (k == "load") {
			sscanf(r, "%d", &a);
			const auto v = insns();
			const auto t = SDL_GetTicks();
			gwin->restore_gamedat(a);
			gwin->read();
			gwin->paint();
			printf("LOAD %.1f M, %u ms\n", (insns() - v) / 1e6, SDL_GetTicks() - t);
		} else if (k == "key") {    // SDL keycode as a number or one letter, then mod
			sscanf(r, "%199s %d", s, &b);
			SDL_Event e{};
			e.type           = SDL_KEYDOWN;
			e.key.keysym.sym = s[1] ? atoi(s) : s[0];
			e.key.keysym.mod = b;
			SDL_PushEvent(&e);
			e.type = SDL_KEYUP;
			SDL_PushEvent(&e);
			until = SDL_GetTicks() + 1;
			return;
		} else if (k == "click") {    // game x y, button, times
			c = 1;
			d = 1;
			sscanf(r, "%d %d %d %d", &a, &b, &c, &d);
			for (int i = 0; i < d; i++) {    // The window has scale 1: screen = game.
				SDL_Event e{};
				e.type          = SDL_MOUSEBUTTONDOWN;
				e.button.button = c;
				e.button.x      = a;
				e.button.y      = b;
				e.button.clicks = i + 1;
				SDL_PushEvent(&e);
				e.type = SDL_MOUSEBUTTONUP;
				SDL_PushEvent(&e);
			}
			until = SDL_GetTicks() + 1;
			return;
		} else {
			printf("unknown: %s", line);
		}
	}
	if (wx || wy) {
		gwin->start_actor(gwin->get_width() / 2 + wx, gwin->get_height() / 2 + wy, wspeed);
	}
}

void init() {
	const char* o = getenv("SCOUT_OUT");
	outdir        = o ? o : ".";
	want_sites    = getenv("SCOUT_SITES") != nullptr;
}

void loop_begin() {
	if (!started) {
		started       = true;
		init();
		printf("STARTUP %.1f M, %u ms\n", insns() / 1e6, SDL_GetTicks());
		const char* n = getenv("SCOUT_SCRIPT");
		script        = n ? fopen(n, "r") : nullptr;
		report("start");
	}
	if (script) {
		run_script();
	}
	loops++;
	at = insns();
}

void tick_end() {
	const auto v = insns();
	tick.add(v - at);
	at = insns();
}

void paint_end(bool did) {
	const auto v = insns();
	if (did) {
		paint.add(v - at);
	}
	at = insns();
}

void show_end(bool did) {
	const auto v = insns();
	if (did) {
		shown.add(v - at);
	}
}
}    // namespace Scout

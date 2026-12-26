// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// See u7_script.h. One command on each line; '#' starts a comment. The
// script runs inside the engine's own event loops, so it goes on in a
// conversation, a menu or a film too.
//
//   game                    wait until the game itself runs (after menus, films)
//   wait MS                 do nothing for a while
//   key K [MOD]             press a key: a letter, a number or an SDL keycode
//   click X Y [BUTTON [N]]  N clicks at a place in the picture
//   hold X Y BUTTON MS      hold a mouse button there (the right one walks)
//   talk NPC                double click on a person, wherever they are
//   call NPC                put a person next to the Avatar
//   choose TEXT             choose this answer in a conversation
//   answers                 list the answers on the screen
//   expect WHAT             "talk" or "notalk": is a conversation going on?
//   here X Y [X Y]          is the Avatar within 8 tiles of the one place or the other?
//   moved X Y              is the Avatar away from there?
//   walk DX DY MS [SPEED]   walk that way
//   glide DX DY MS [TILES]  move so many tiles a second, through anything
//   tp X Y Z                put the party somewhere else
//   hour H                  set the clock
//   sum                     a number for the ground and the things near the Avatar
//   music N, speech N       play a track or a voice of the game
//   full N                  draw the whole picture N times, and measure it
//   save N, load N          a saved game, measured
//   crash                   an error in the engine, which makes an emergency save
//   cut N                   the power goes in the middle of the Nth step on the card; -1: the card is full
//   shot NAME               write the picture as NAME.ppm
//   mark NAME               write what the time since the last mark cost
//   leave                   end the program

#include "u7_script.h"

#ifdef U7_SCRIPT

#	include "Audio.h"
#	include "actors.h"
#	include "conversation.h"
#	include "exceptions.h"
#	include "gameclk.h"
#	include "chunks.h"
#	include "chunkter.h"
#	include "gamemap.h"
#	include "gamewin.h"
#	include "iwin8.h"
#	include "objiter.h"
#	include "schedule.h"
#	include "u7_files.h"
#	include "u7_sys.h"
#	include "ucmachine.h"

#	include <cstdio>
#	include <cstdlib>
#	include <cstring>
#	include <deque>
#	include <string>

#	undef SDL_PollEvent
#	undef SDL_GetMouseState
extern "C" int    SDL_PollEvent(SDL_Event* event);
extern "C" Uint32 SDL_GetMouseState(int* x, int* y);
#	ifndef ESP_PLATFORM
void     u7_profile_long(bool keep);    // tools/host/pc_sys.cc
unsigned u7_throws();
#	endif

namespace {
	struct Sum {
		const char* name;
		double      sum, max;
		unsigned    n;
	};

	Sum sums[] = {
			{ "tick", 0, 0, 0},
            {"paint", 0, 0, 0},
            { "show", 0, 0, 0},
            {"ahead", 0, 0, 0},
            { "full", 0, 0, 0},
    };
	FILE*                 script = nullptr;
	std::string           folder;
	std::deque<SDL_Event> events;
	Uint32                until = 0, since = 0;
	unsigned              loops = 0;
	Uint32                last_ms = 0;
	double                last  = 0, mark_cost = 0;
	bool                  started = false, busy = false, waiting = false;
	int                   walk_x = 0, walk_y = 0, walk_speed = 125;
	int                   glide_x = 0, glide_y = 0, glide_rate = 0, glide_done = 0;
	Uint32                glide_from = 0;
	int                   held = 0, held_x = 0, held_y = 0;
	int                   line_number = 0;

	void add(Sum& s, double v) {
		s.sum += v;
		s.max = v > s.max ? v : s.max;
		s.n++;
	}

	void report(const char* name) {
		const Uint32 ms   = SDL_GetTicks() - since;
		auto*        gwin = Game_window::get_instance();
		size_t       used = 0;
		size_t       peak = 0;
		u7_heap(&used, &peak, true);
		int hour = -1;
		int tx = 0, ty = 0, tz = 0;
		if (gwin && gwin->get_main_actor()) {
			const auto t = gwin->get_main_actor()->get_tile();
			tx = t.tx, ty = t.ty, tz = t.tz;
			hour = gwin->get_clock()->get_hour();
		}
		const double c = u7_cost();
		u7_log("MARK %s: %u ms, cost %.1f, %u loops, heap %u, peak %u, at %d,%d,%d, hour %d", name,
			   static_cast<unsigned>(ms), c - mark_cost, loops, static_cast<unsigned>(used), static_cast<unsigned>(peak),
			   tx, ty, tz, hour);
		for (Sum& s : sums) {
			if (s.n) {
				u7_log("  %s: n %u, mean %.3f, max %.3f, a second %.1f", s.name, s.n, s.sum / s.n, s.max,
					   s.sum / (ms ? ms : 1) * 1000);
			}
			s.sum = s.max = 0;
			s.n           = 0;
		}
		static U7_file_stats before;
		const U7_file_stats  f = u7_files_stats();
#	ifndef ESP_PLATFORM
		static unsigned throws;
		u7_log("  throws: %u", u7_throws() - throws);
		throws = u7_throws();
#	endif
		u7_log("  files: %u opened, %u not there, %u known; %u reads of %lu bytes; cache hits %lu; %u writes",
			   f.opens - before.opens, f.failed - before.failed, f.known - before.known, f.reads - before.reads,
			   f.bytes - before.bytes, f.hits - before.hits, f.writes - before.writes);
		before = f;
		const u7_sound_stats_t a = u7_sound_take_stats();
		if (a.frames) {
			const double secs = a.frames / 44100.0;
			u7_log("  sound: %.1f s, cost a second %.2f, dearest block %.3f, peak %d", secs, a.cost / secs, a.longest, a.peak);
		}
		loops  = 0;
		since  = SDL_GetTicks();
		mark_cost = last = u7_cost();
	}

	void shot(const char* name) {
		auto*       win  = Game_window::get_instance()->get_win();
		const int   w    = win->get_game_width();
		const int   h    = win->get_game_height();
		const auto* bits = win->get_ib8()->get_bits();
		const int   lw   = win->get_ib8()->get_line_width();
		const auto* pal  = win->get_palette();
		FILE*       f    = fopen((folder + "/" + name + ".ppm").c_str(), "wb");
		if (!f) {
			return;
		}
		fprintf(f, "P6 %d %d 255\n", w, h);
		std::string line(static_cast<size_t>(w) * 3, 0);
		for (int y = 0; y < h; y++) {
			for (int x = 0; x < w; x++) {
				memcpy(&line[x * 3], pal + 3 * bits[y * lw + x], 3);
			}
			fwrite(line.data(), 1, line.size(), f);
		}
		fclose(f);
	}

	void add_click(int x, int y, int button, int times) {
		SDL_Event e;
		memset(&e, 0, sizeof(e));
		e.type     = SDL_MOUSEMOTION;
		e.motion.x = x;
		e.motion.y = y;
		events.push_back(e);
		for (int i = 0; i < times; i++) {
			memset(&e, 0, sizeof(e));
			e.type          = SDL_MOUSEBUTTONDOWN;
			e.button.button = static_cast<Uint8>(button);
			e.button.state  = SDL_PRESSED;
			e.button.clicks = 1;
			e.button.x      = x;
			e.button.y      = y;
			events.push_back(e);
			e.type         = SDL_MOUSEBUTTONUP;
			e.button.state = SDL_RELEASED;
			events.push_back(e);
		}
	}

	void add_key(int sym, int mod) {
		SDL_Event e;
		memset(&e, 0, sizeof(e));
		e.type           = SDL_KEYDOWN;
		e.key.state      = SDL_PRESSED;
		e.key.keysym.sym = sym;
		e.key.keysym.mod = static_cast<Uint16>(mod);
		events.push_back(e);
		if (sym >= ' ' && sym <= '~' && !mod && SDL_IsTextInputActive()) {
			SDL_Event t;
			memset(&t, 0, sizeof(t));
			t.type         = SDL_TEXTINPUT;
			t.text.text[0] = static_cast<char>(sym);
			events.push_back(t);
		}
		e.type      = SDL_KEYUP;
		e.key.state = SDL_RELEASED;
		events.push_back(e);
	}

	Conversation* conversation() {
		auto* gwin = Game_window::get_instance();
		auto* uc   = gwin ? gwin->get_usecode() : nullptr;
		return uc ? uc->get_conversation() : nullptr;
	}

	// The same place in two builds must give the same numbers. People and
	// animals walk about, so they do not count. A part of the map that one build
	// has read ahead and the other has not is read first.
	void sum() {
		auto*      gwin   = Game_window::get_instance();
		auto*      map    = gwin->get_map();
		const auto t      = gwin->get_main_actor()->get_tile();
		unsigned   ground = 0, things = 0, number = 0;
		for (int dy = -4; dy <= 4; dy++) {
			for (int dx = -4; dx <= 4; dx++) {
				const int  cx    = (t.tx / c_tiles_per_chunk + dx + c_num_chunks) % c_num_chunks;
				const int  cy    = (t.ty / c_tiles_per_chunk + dy + c_num_chunks) % c_num_chunks;
				map->ensure_chunk_read(cx, cy);
				Map_chunk* chunk = map->get_chunk(cx, cy);
				for (int y = 0; y < c_tiles_per_chunk; y++) {
					for (int x = 0; x < c_tiles_per_chunk; x++) {
						const ShapeID id = chunk->get_flat(x, y);
						ground = ground * 31 + static_cast<unsigned>(id.get_shapenum() * 32 + id.get_framenum());
					}
				}
				Object_iterator next(chunk->get_objects());
				while (Game_object* obj = next.get_next()) {
					if (!obj->as_actor()) {
						things += static_cast<unsigned>((obj->get_shapenum() + 1) * (obj->get_tx() + 17 * obj->get_ty() + 293 * obj->get_lift() + 1));
						number++;
					}
				}
			}
		}
		u7_log("SUM at %d,%d: ground %08x, %u things %08x", t.tx, t.ty, ground, number, things);
	}

	void run_line(char* line) {
		auto* gwin = Game_window::get_instance();
		char  k[32] = "", s[160] = "";
		int   a = 0, b = 0, c = 0, d = 0;
		int   used = 0;
		if (sscanf(line, "%31s%n", k, &used) != 1 || k[0] == '#') {
			return;
		}
		const char*       r   = line + used;
		const std::string cmd = k;
		if (cmd == "game") {
			waiting = true;
		} else if (cmd == "wait") {
			sscanf(r, "%d", &a);
			until = SDL_GetTicks() + a;
		} else if (cmd == "key") {
			sscanf(r, "%159s %d", s, &b);
			add_key(s[1] ? atoi(s) : s[0], b);
		} else if (cmd == "click") {
			c = d = 1;
			sscanf(r, "%d %d %d %d", &a, &b, &c, &d);
			add_click(a, b, c, d);
		} else if (cmd == "hold") {
			sscanf(r, "%d %d %d %d", &held_x, &held_y, &held, &a);
			SDL_Event e;
			memset(&e, 0, sizeof(e));
			e.type     = SDL_MOUSEMOTION;
			e.motion.x = held_x;
			e.motion.y = held_y;
			events.push_back(e);
			until = SDL_GetTicks() + a;
		} else if (cmd == "talk" || cmd == "call") {
			sscanf(r, "%d", &a);
			Actor* npc = gwin->get_npc(a);
			if (!npc) {
				u7_log("SCRIPT %d: no person %d", line_number, a);
			} else if (cmd == "call") {
				Tile_coord t = gwin->get_main_actor()->get_tile();
				t.tx += 2;
				npc->set_schedule_type(Schedule::stand);
				npc->move(t);
			} else {
				int x, y;
				gwin->get_shape_location(npc, x, y);
				const Shape_frame* f = npc->get_shape();
				if (f) {    // the middle of the picture, not its foot
					x += (f->get_xright() - f->get_xleft()) / 2;
					y += (f->get_ybelow() - f->get_yabove()) / 2;
				}
				const auto t = npc->get_tile();
				u7_log("SCRIPT %d: person %d (%s) is at %d,%d,%d, picture %d,%d", line_number, a,
					   npc->get_npc_name().c_str(), t.tx, t.ty, t.tz, x, y);
				add_click(x, y, 1, 2);
			}
		} else if (cmd == "choose") {
			while (*r == ' ') {
				r++;
			}
			std::string want(r);
			while (!want.empty() && (want.back() == '\n' || want.back() == '\r' || want.back() == ' ')) {
				want.pop_back();
			}
			auto*     conv = conversation();
			const int n    = conv && conv->get_num_faces_on_screen() > 0 ? conv->locate_answer(want.c_str()) : -1;
			if (n < 0) {
				u7_log("SCRIPT %d: FAILED, no answer \"%s\"", line_number, want.c_str());
			} else {
				static const char keys[] = "123456789abcdefghijklmnopqrstuvwxyz";
				u7_log("SCRIPT %d: answer \"%s\"", line_number, want.c_str());
				add_key(keys[n], 0);
			}
		} else if (cmd == "answers") {
			auto* conv = conversation();
			u7_log("SCRIPT %d: %d answers, %d faces", line_number, conv ? conv->get_num_answers() : 0,
				   conv ? conv->get_num_faces_on_screen() : 0);
			for (int i = 0; conv && i < conv->get_num_answers(); i++) {
				u7_log("  answer %d: %s", i + 1, conv->get_answer(i));
			}
		} else if (cmd == "expect") {
			sscanf(r, "%159s", s);
			const bool now  = conversation() && conversation()->get_num_faces_on_screen() > 0;
			const bool want = !strcmp(s, "talk");
			u7_log("SCRIPT %d: %s, expected %s", line_number, now == want ? "OK" : "FAILED", s);
		} else if (cmd == "moved") {
			// The walk from this place was a walk: in Serpent Isle's opening
			// scene, and in front of a wall, nobody goes anywhere.
			sscanf(r, "%d %d", &a, &b);
			const auto t    = gwin->get_main_actor()->get_tile();
			const bool away = abs(t.tx - a) + abs(t.ty - b) > 5;
			u7_log("SCRIPT %d: %s, at %d,%d after %d,%d", line_number, away ? "OK" : "FAILED", t.tx, t.ty, a, b);
		} else if (cmd == "here") {
			c = d = -100;
			sscanf(r, "%d %d %d %d", &a, &b, &c, &d);
			const auto t     = gwin->get_main_actor()->get_tile();
			const bool one   = abs(t.tx - a) <= 8 && abs(t.ty - b) <= 8;
			const bool other = abs(t.tx - c) <= 8 && abs(t.ty - d) <= 8;
			u7_log("SCRIPT %d: %s, at %d,%d", line_number, one ? "OK, the first place" : other ? "OK, the second place" : "FAILED", t.tx, t.ty);
		} else if (cmd == "walk") {
			d = 125;
			sscanf(r, "%d %d %d %d", &walk_x, &walk_y, &a, &d);
			walk_speed = d;
			until      = SDL_GetTicks() + a;
		} else if (cmd == "glide") {
			// Over anything, so many tiles a second: for the reading of the map.
			glide_from = SDL_GetTicks();
			d          = 12;
			sscanf(r, "%d %d %d %d", &glide_x, &glide_y, &a, &d);
			glide_rate = d;
			glide_done = 0;
			until      = glide_from + a;
		} else if (cmd == "tp") {
			sscanf(r, "%d %d %d", &a, &b, &c);
			gwin->teleport_party(Tile_coord(a, b, c), true);
			gwin->paint();
		} else if (cmd == "hour") {
			sscanf(r, "%d", &a);
			gwin->get_clock()->set_hour(a);
			gwin->get_clock()->set_palette();
		} else if (cmd == "sum") {
			sum();
		} else if (cmd == "music") {
			sscanf(r, "%d", &a);
			const double v = u7_cost();
			const bool ok = Audio::get_ptr()->start_music(a, false);
			u7_log("SCRIPT %d: music %d %s, cost %.1f", line_number, a, ok ? "OK" : "FAILED", u7_cost() - v);
		} else if (cmd == "speech") {
			sscanf(r, "%d", &a);
			const double v = u7_cost();
			const bool ok = Audio::get_ptr()->start_speech(a);
			u7_log("SCRIPT %d: speech %d %s, cost %.1f", line_number, a, ok ? "OK" : "FAILED", u7_cost() - v);
		} else if (cmd == "full") {
			sscanf(r, "%d", &a);
			for (int i = 0; i < a; i++) {
				const double v = u7_cost();
				gwin->set_all_dirty();
				gwin->paint_dirty();
				add(sums[4], u7_cost() - v);
			}
		} else if (cmd == "save" || cmd == "load") {
			sscanf(r, "%d", &a);
			const double v = u7_cost();
			const Uint32 t = SDL_GetTicks();
			if (cmd == "save") {
				gwin->write();
				gwin->save_gamedat(a, "test");
			} else {
				gwin->restore_gamedat(a);
				gwin->read();
				gwin->paint();
			}
			u7_log("%s: %u ms, cost %.1f", k, static_cast<unsigned>(SDL_GetTicks() - t), u7_cost() - v);
		} else if (cmd == "crash") {
			throw exult_exception("a test of the emergency save");
		} else if (cmd == "cut") {
			sscanf(r, "%d", &a);
			u7_files_cut(a);
		} else if (cmd == "shot" || cmd == "mark") {
			sscanf(r, "%159s", s);
			cmd == "shot" ? shot(s) : report(s);
		} else if (cmd == "leave") {
			report("leave");
			u7_leave();
		} else {
			u7_log("SCRIPT %d: unknown command %s", line_number, k);
		}
	}

	void run_script() {
		if (busy || !script || (waiting && !started)) {
			return;
		}
		waiting = false;
		busy = true;
		while (script && !waiting && events.empty() && SDL_GetTicks() >= until) {
			walk_x = walk_y = held = glide_x = glide_y = 0;
			char line[200];
			if (!fgets(line, sizeof(line), script)) {
				fclose(script);
				script = nullptr;
				u7_log("SCRIPT ended");
				break;
			}
			line_number++;
			run_line(line);
		}
		auto* gwin = Game_window::get_instance();
		if ((walk_x || walk_y) && started && gwin->main_actor_can_act()) {
			gwin->start_actor(gwin->get_width() / 2 + walk_x, gwin->get_height() / 2 + walk_y, walk_speed);
		}
		if ((glide_x || glide_y) && started && gwin->main_actor_can_act()) {
			const int now = static_cast<int>(SDL_GetTicks() - glide_from) * glide_rate / 1000;
			for (; glide_done < now; glide_done++) {
				auto*      act = gwin->get_main_actor();
				const auto t   = act->get_tile();
				act->move((t.tx + glide_x + c_num_tiles) % c_num_tiles, (t.ty + glide_y + c_num_tiles) % c_num_tiles, 0);
				gwin->scroll_if_needed(act, act->get_tile());
			}
		}
		busy = false;
	}
}    // namespace

bool u7_script_open(const char* path, const char* output_folder) {
	folder = output_folder;
	script = fopen(path, "r");
	return script != nullptr;
}

extern "C" int u7_poll_event(SDL_Event* event) {
	// One command in a round of the loop, and only when the round is not
	// about an event: the engine sees the events of a command in one round.
	if (events.empty()) {
		run_script();
	}
	if (!events.empty()) {
		if (event) {
			*event = events.front();
			events.pop_front();
		}
		return 1;
	}
	return SDL_PollEvent(event);
}

extern "C" Uint32 u7_mouse_state(int* x, int* y) {
	if (held) {
		if (x) {
			*x = held_x;
		}
		if (y) {
			*y = held_y;
		}
		return SDL_BUTTON(held);
	}
	return SDL_GetMouseState(x, y);
}

void u7_measure(U7_mark mark, bool did_something) {
	const double now = u7_cost();
	if (!started) {
		started = true;
		report("start-up");
	} else if (mark == U7_LOOP) {
		loops++;
	} else if (did_something) {
		add(sums[mark - U7_TICK], now - last);
#	ifndef ESP_PLATFORM
		static unsigned throws;
		if (mark == U7_TICK && u7_throws() - throws > 2) {
			u7_log("  %u throws in a turn", u7_throws() - throws);
		}
		throws = u7_throws();
		u7_profile_long(mark == U7_TICK && now - last > 15);
#	endif
		if (mark == U7_TICK && now - last > 15) {
			const auto t = Game_window::get_instance()->get_main_actor()->get_tile();
			u7_log("  long tick: cost %.1f, %u ms at %d,%d", now - last, static_cast<unsigned>(SDL_GetTicks() - last_ms), t.tx, t.ty);
		}
	}
	last    = u7_cost();
	last_ms = SDL_GetTicks();
}

#endif    // U7_SCRIPT

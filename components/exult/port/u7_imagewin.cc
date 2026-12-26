// SPDX-FileCopyrightText: 1998-2001 Jeffrey S. Freedman
// SPDX-FileCopyrightText: 2000-2025 The Exult Team
// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// The game's window, in the place of Exult's imagewin/imagewin.cc and its
// scalers. Exult draws in 8 bits; upstream then scales that into a 32-bit
// surface and hands it to SDL. Here there is one 8-bit surface, the size of
// the game's picture, and u7_picture_show() (u7_sys.h) puts it on the panel
// through the palette. get_draw_dims(), string_to_fillmode() and
// fillmode_to_string() are upstream's, unchanged.

#ifdef HAVE_CONFIG_H
#	include <config.h>
#endif

#include "ArbScaler.h"
#include "Configuration.h"
#include "common_types.h"
#include "ignore_unused_variable_warning.h"
#include "imagewin.h"
#include "istring.h"
#include "manip.h"
#include "mouse.h"
#include "u7_sys.h"

#include <SDL.h>

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <string>

const Image_window::ScalerType  Image_window::NoScaler(-1);
const Image_window::ScalerConst Image_window::point("Point");
const Image_window::ScalerConst Image_window::interlaced("Interlaced");
const Image_window::ScalerConst Image_window::bilinear("Bilinear");
const Image_window::ScalerConst Image_window::BilinearPlus("BilinearPlus");
const Image_window::ScalerConst Image_window::SaI("2xSaI");
const Image_window::ScalerConst Image_window::SuperEagle("SuperEagle");
const Image_window::ScalerConst Image_window::Super2xSaI("Super2xSaI");
const Image_window::ScalerConst Image_window::Scale2x("Scale2x");
const Image_window::ScalerConst Image_window::Hq2x("Hq2X");
const Image_window::ScalerConst Image_window::Hq3x("Hq3x");
const Image_window::ScalerConst Image_window::Hq4x("Hq4x");
const Image_window::ScalerConst Image_window::_2xBR("2xBR");
const Image_window::ScalerConst Image_window::_3xBR("3xBR");
const Image_window::ScalerConst Image_window::_4xBR("4xBR");
const Image_window::ScalerConst Image_window::NumScalers(nullptr);

Image_window::ScalerVector        Image_window::p_scalers;
const Image_window::ScalerVector& Image_window::Scalers = Image_window::p_scalers;

std::map<uint32, Image_window::Resolution>        Image_window::p_resolutions;
const std::map<uint32, Image_window::Resolution>& Image_window::Resolutions = Image_window::p_resolutions;
bool            Image_window::any_res_allowed;
const bool&     Image_window::AnyResAllowed = Image_window::any_res_allowed;
int             Image_window::force_bpp     = 0;
int             Image_window::desktop_depth = 0;
int             Image_window::windowed      = 0;
float           Image_window::nativescale   = 1.0f;
SDL_DisplayMode Image_window::desktop_displaymode;

SDL_PixelFormat* ManipBase::fmt;
SDL_Color        ManipBase::colors[256];

namespace {
	constexpr int PANEL_W = 800;
	constexpr int PANEL_H = 480;

	// The intro of The Black Gate asks for a scaler from 8 bits to 8 bits
	// (gamemgr/bggame.cc, the zoom into and out of the screen). There the
	// surface of the source has its width and height exchanged, so only the
	// pitch counts.
	class Point_scaler final : public Pentagram::ArbScaler {
	public:
		Point_scaler() {
			Scale8To8 = scale;
		}

		const char* ScalerName() const override {
			return "Point";
		}

		const char* ScalerDesc() const override {
			return "Point scaler";
		}

		const char* ScalerCopyright() const override {
			return "";
		}

	private:
		static bool scale(
				SDL_Surface* tex, sint32 sx, sint32 sy, sint32 sw, sint32 sh, uint8* pixel, sint32 dw, sint32 dh,
				sint32 pitch, bool) {
			if (sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) {
				return false;
			}
			const auto* from = static_cast<const uint8*>(tex->pixels) + sy * tex->pitch + sx;
			for (int y = 0; y < dh; y++) {
				const uint8* line = from + (y * sh / dh) * tex->pitch;
				for (int x = 0; x < dw; x++) {
					pixel[x] = line[x * sw / dw];
				}
				pixel += pitch;
			}
			return true;
		}
	};
}    // namespace

Image_window::ScalerVector::ScalerVector() {
	push_back({"Point", 0xFFFFFFFF, new Point_scaler(), nullptr, nullptr, nullptr, nullptr, nullptr});
}

Image_window::ScalerVector::~ScalerVector() {
	for (auto& it : *this) {
		delete it.arb;
	}
}

Image_window::ScalerType Image_window::get_scaler_for_name(const char* scaler) {
	for (int s = 0; s < NumScalers; s++) {
		if (!Pentagram::strcasecmp(scaler, Scalers[s].name)) {
			return s;
		}
	}
	return NoScaler;
}

int Image_window::Get_best_bpp(int w, int h, int bpp, uint32 flags) {
	ignore_unused_variable_warning(w, h, bpp, flags);
	return 8;
}

void Image_window::static_init() {
	// The sizes in the menu: twice and once the size of the panel's pixels,
	// and the size of the original game.
	for (const Resolution r : {Resolution{320, 200}, Resolution{400, 240}, Resolution{800, 480}}) {
		p_resolutions[(r.width << 16) | r.height] = r;
	}
}

Image_window::~Image_window() {
	free_surface();
	delete ibuf;
	SDL_DestroyWindow(screen_window);
	screen_window = nullptr;
}

void Image_window::create_surface(unsigned int w, unsigned int h) {
	// "Not palettized": the engine then calls show() after it turned the
	// palette (gamewin.cc, rotatecolours()), 10 times a second with scale 1.
	uses_palette    = false;
	scaler          = point;
	fill_scaler     = point;
	int real        = scale > 0 ? scale : 1;
	scale           = 1;
	int width       = static_cast<int>(w) / real;
	int height      = static_cast<int>(h) / real;
	if (width < 320 || height < 200 || width > PANEL_W || height > PANEL_H || !u7_picture_size(width, height)) {
		u7_log("No picture of %dx%d: 400x240", width, height);
		width      = 400;
		height     = 240;
		game_width = game_height = 0;
		if (!u7_picture_size(width, height)) {
			u7_log("No memory for the picture");
			exit(-1);
		}
	}
	get_draw_dims(width, height, 1, fill_mode, game_width, game_height, inter_width, inter_height);
	// Nothing is stretched here: the game's area lies in the middle.
	game_width        = std::min(game_width, width);
	game_height       = std::min(game_height, height);
	inter_width       = width;
	inter_height      = height;
	saved_game_width  = game_width;
	saved_game_height = game_height;
	if (screen_window == nullptr) {
		screen_window = SDL_CreateWindow("", 0, 0, width, height, SDL_WINDOW_HIDDEN);
	}
	draw_surface = SDL_CreateRGBSurface(0, width, height, 8, 0, 0, 0, 0);
	if (draw_surface == nullptr) {
		u7_log("No memory for the picture");
		exit(-1);
	}
	paletted_surface = inter_surface = display_surface = draw_surface;

	ibuf->width      = width;
	ibuf->height     = height;
	ibuf->line_width = draw_surface->pitch / ibuf->pixel_size;
	// The offset is the top left pixel of the game's area.
	ibuf->offset_x = (get_full_width() - get_game_width()) / 2;
	ibuf->offset_y = (get_full_height() - get_game_height()) / 2;
	ibuf->bits     = static_cast<unsigned char*>(draw_surface->pixels) - get_start_x() - get_start_y() * ibuf->line_width;
}

bool Image_window::create_scale_surfaces(int w, int h, int bpp) {
	ignore_unused_variable_warning(w, h, bpp);
	return false;
}

bool Image_window::try_scaler(int w, int h) {
	ignore_unused_variable_warning(w, h);
	return true;
}

void Image_window::free_surface() {
	if (draw_surface != nullptr) {
		SDL_FreeSurface(draw_surface);
	}
	paletted_surface = inter_surface = draw_surface = display_surface = nullptr;
	ibuf->bits = nullptr;
}

std::unique_ptr<Image_buffer> Image_window::create_buffer(int w, int h) {
	return ibuf->create_another(w, h);
}

void Image_window::resized(
		unsigned int neww, unsigned int newh, bool newfs, unsigned int newgw, unsigned int newgh, int newsc,
		int newscaler, FillMode fmode, int fillsclr) {
	free_surface();
	scale       = newsc;
	scaler      = newscaler;
	fullscreen  = newfs;
	game_width  = newgw;
	game_height = newgh;
	fill_mode   = fmode;
	fill_scaler = fillsclr;
	create_surface(neww, newh);
}

void Image_window::show(int x, int y, int w, int h) {
	if (!ready()) {
		return;
	}
	int srcx = 0;
	int srcy = 0;
	if (!ibuf->clip(srcx, srcy, w, h, x, y)) {
		return;
	}
	x -= get_start_x();
	y -= get_start_y();
	UpdateRect(draw_surface, x, y, w, h);
}

void Image_window::UpdateRect(SDL_Surface* surf, int x, int y, int w, int h) {
	static uint8              rgb[768];
	static uint32             version = 0;
	static const SDL_Palette* of      = nullptr;
	const SDL_Palette*        pal     = surf->format->palette;
	const bool                fresh   = pal != of || pal->version != version;
	if (fresh) {
		of      = pal;
		version = pal->version;
		for (int i = 0; i < 256; i++) {
			rgb[i * 3]     = pal->colors[i].r;
			rgb[i * 3 + 1] = pal->colors[i].g;
			rgb[i * 3 + 2] = pal->colors[i].b;
		}
	}
	u7_picture_show(static_cast<const uint8*>(surf->pixels), surf->pitch, rgb, fresh, x, y, w, h);
}

void Image_window::toggle_fullscreen() {}

// No scaler reads past the edge of the picture: there is no guard band.
void Image_window::BeginPaintIntoGuardBand(int* x, int* y, int* w, int* h) {
	if (x && w && *x + *w > ibuf->width) {
		*w = ibuf->width - *x;
	}
	if (y && h && *y + *h > ibuf->height) {
		*h = ibuf->height - *y;
	}
}

void Image_window::EndPaintIntoGuardBand() {}

void Image_window::FillGuardband() {}

bool Image_window::screenshot(SDL_RWops* dst) {
	ignore_unused_variable_warning(dst);
	return false;
}

void Image_window::set_title(const char* title) {
	SDL_SetWindowTitle(screen_window, title);
}

int Image_window::get_display_width() {
	return display_surface->w;
}

int Image_window::get_display_height() {
	return display_surface->h;
}

void Image_window::screen_to_game(int sx, int sy, bool fast, int& gx, int& gy) {
	gx = sx + get_start_x();
	gy = sy + get_start_y();
	if (fast && Mouse::mouse) {
		Mouse::mouse->apply_fast_offset(gx, gy);
	}
}

void Image_window::game_to_screen(int gx, int gy, bool fast, int& sx, int& sy) {
	if (fast && Mouse::mouse) {
		Mouse::mouse->unapply_fast_offset(gx, gy);
	}
	sx = gx - get_start_x();
	sy = gy - get_start_y();
}

int Image_window::VideoModeOK(int width, int height) {
	return width <= PANEL_W && height <= PANEL_H ? 8 : 0;
}

bool Image_window::get_draw_dims(
		int sw, int sh, int scale, FillMode fillmode, int& gw, int& gh, int& iw,
		int& ih) {
	// Handle each type separately

	if (fillmode == Fill) {
		if (gw == 0 || gh == 0) {
			gw = sw / scale;
			gh = sh / scale;
		}

		iw = gw * scale;

		ih = gh * scale;
	} else if (fillmode == Fit) {
		if (gw == 0 || gh == 0) {
			gw = sw / scale;
			gh = sh / scale;
		}

		// Height determines the scaling factor
		if (sw * gh >= sh * gw) {
			ih = gh * scale;

			iw = (sw * ih) / (sh);
		}
		// Width determines the scaling factor
		else {
			iw = gw * scale;

			ih = (sh * iw) / (sw);
		}
	} else if (fillmode == AspectCorrectFit) {
		if (gw == 0 || gh == 0) {
			gw = sw / scale;
			gh = (sh * 5) / (scale * 6);
		}

		// Height determines the scaling factor
		if (sw * gh * 6 >= sh * gw * 5) {
			if (gh == (sh * 5) / (scale * 6)) {
				ih = (sh * 5) / 6;
			} else {
				ih = gh * scale;
			}

			iw = (sw * ih * 6) / (sh * 5);
		}
		// Width determines the scaling factor
		else {
			if (gw == sw / scale) {
				iw = sw;
			} else {
				iw = gw * scale;
			}

			ih = (sh * iw * 5) / (sw * 6);
		}
	} else if (fillmode >= Centre && fillmode < (1 << 16)) {
		const int factor        = 2 + ((fillmode - Centre) / 2);
		const int aspect_factor = (fillmode & 1) ? 5 : 6;

		if (gw == 0 || gh == 0) {
			gw = (sw * 2) / (factor * scale);
			gh = (sh * aspect_factor) / (3 * factor * scale);
		}

		iw = (sw * 2) / factor;
		ih = (sh * aspect_factor) / (3 * factor);

		if (gw * scale > iw) {
			gw = iw / scale;
		}

		if (gh * scale > ih) {
			gh = ih / scale;
		}
	} else {
		const int fw = fillmode & 0xFFFF;
		const int fh = (fillmode >> 16) & 0xFFFF;

		if (!fw || !fh) {
			return false;
		}

		if (gw == 0 || gh == 0) {
			gw = fw / scale;
			gh = fh / scale;
		}

		if (fw > sw) {
			gw = (gw * sw) / fw;
			iw = gw * scale;
		} else {
			iw = (sw * gw * scale) / fw;
		}

		if (fh > sh) {
			gh = (gh * sh) / fh;
			ih = gh * scale;
		} else {
			ih = (sh * gh * scale) / fh;
		}
	}

	// If there is a rounding error don't scale twice, just centre
	if (iw == (sw / scale) * scale) {
		iw = sw;
	}
	if (ih == (sh / scale) * scale) {
		ih = sh;
	}

	return true;
}

Image_window::FillMode Image_window::string_to_fillmode(const char* str) {
	// If only C++ had reflection capabilities...

	if (!Pentagram::strcasecmp(str, "Fill")) {
		return Fill;
	} else if (!Pentagram::strcasecmp(str, "Fit")) {
		return Fit;
	} else if (!Pentagram::strcasecmp(str, "Aspect Correct Fit")) {
		return AspectCorrectFit;
	} else if (
			!Pentagram::strcasecmp(str, "Centre")
			|| !Pentagram::strcasecmp(str, "Center")) {
		return Centre;
	} else if (
			!Pentagram::strcasecmp(str, "Aspect Correct Centre")
			|| !Pentagram::strcasecmp(str, "Aspect Correct Center")
			|| !Pentagram::strcasecmp(str, "Centre Aspect Correct")
			|| !Pentagram::strcasecmp(str, "Center Aspect Correct")) {
		return AspectCorrectCentre;
	} else if (
			!Pentagram::strncasecmp(str, "Centre ", 7)
			|| !Pentagram::strncasecmp(str, "Center ", 7)) {
		str += 7;
		if (*str != 'X' && *str != 'x') {
			return static_cast<FillMode>(0);
		}

		++str;
		if (!std::isdigit(static_cast<unsigned char>(*str))) {
			return static_cast<FillMode>(0);
		}

		char*               end;
		const unsigned long f = std::strtoul(str, &end, 10);
		str += (end - str);

		if (f >= (65536 - Centre) / 2 || *str) {
			return static_cast<FillMode>(0);
		}

		return static_cast<FillMode>(Centre + f * 2);
	} else if (
			!Pentagram::strncasecmp(str, "Aspect Correct Centre ", 22)
			|| !Pentagram::strncasecmp(str, "Aspect Correct Center ", 22)
			|| !Pentagram::strncasecmp(str, "Centre Aspect Correct ", 22)
			|| !Pentagram::strncasecmp(str, "Center Aspect Correct ", 22)) {
		str += 22;
		if (*str != 'X' && *str != 'x') {
			return static_cast<FillMode>(0);
		}

		++str;
		if (!std::isdigit(static_cast<unsigned char>(*str))) {
			return static_cast<FillMode>(0);
		}

		char*               end;
		const unsigned long f = std::strtoul(str, &end, 10);
		str += (end - str);

		if (f >= (65536 - AspectCorrectCentre) / 2 || *str) {
			return static_cast<FillMode>(0);
		}

		return static_cast<FillMode>(AspectCorrectCentre + f * 2);
	} else {
		if (!std::isdigit(static_cast<unsigned char>(*str))) {
			return static_cast<FillMode>(0);
		}

		char*               end;
		const unsigned long fx = std::strtoul(str, &end, 10);
		str += (end - str);

		if (fx > 65535 || (*str != 'X' && *str != 'x')) {
			return static_cast<FillMode>(0);
		}

		++str;
		if (!std::isdigit(static_cast<unsigned char>(*str))) {
			return static_cast<FillMode>(0);
		}

		const unsigned long fy = std::strtoul(str, &end, 10);
		str += (end - str);

		if (fy > 65535 || *str) {
			return static_cast<FillMode>(0);
		}

		return static_cast<FillMode>(fx | (fy << 16));
	}
}

bool Image_window::fillmode_to_string(FillMode fmode, std::string& str) {
	// If only C++ had reflection capabilities...

	if (fmode == Fill) {
		str = "Fill";
		return true;
	} else if (fmode == Fit) {
		str = "Fit";
		return true;
	} else if (fmode == AspectCorrectFit) {
		str = "Aspect Correct Fit";
		return true;
	} else if (fmode >= Centre && fmode < (1 << 16)) {
		const int factor = 2 + ((fmode - Centre) / 2);
		char      factor_str[16];

		if (factor == 2) {
			factor_str[0] = 0;
		} else {
			snprintf(
					factor_str, sizeof(factor_str),
					(factor & 1) ? " x%d.5" : " x%d", factor / 2);
		}

		if (fmode & 1) {
			str = std::string("Aspect Correct Centre")
				  + std::string(factor_str);
		} else {
			str = std::string("Centre") + std::string(factor_str);
		}
		return true;
	} else {
		const int fw = fmode & 0xFFFF;
		const int fh = (fmode >> 16) & 0xFFFF;

		if (!fw || !fh) {
			return false;
		}

		char factor_str[16];
		snprintf(factor_str, sizeof(factor_str), "%dx%d", fw, fh);
		str = std::string(factor_str);

		return true;
	}

	return false;
}

// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

namespace Scout {
	void init();
	void loop_begin();
	void tick_end();
	void paint_end(bool did);
	void show_end(bool did);
	void audio_begin();
	void audio_end();
}    // namespace Scout

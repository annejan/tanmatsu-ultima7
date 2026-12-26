#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Scout tool: put the measuring hook of scout/hook/ into a build copy of Exult 1.12.1.
Usage: scout/apply-hook.py host/b32-upstream-v1.12.1-hook"""
import shutil, sys, os
b = sys.argv[1]
here = os.path.dirname(os.path.abspath(__file__))
for f in ("scout_hook.cc", "scout_hook.h"):
    shutil.copy(f"{here}/hook/{f}", b)
def sub(path, pairs):
    s = open(f"{b}/{path}").read()
    for old, new in pairs:
        if new in s:
            continue
        start = s.index("// Lerping stuff") if "rotatecolours" in old else 0
        assert start or s.count(old) == 1, (path, old, s.count(old))
        i = s.index(old, start)
        s = s[:i] + new + s[i + len(old):]
    open(f"{b}/{path}", "w").write(s)
sub("exult.cc", [
    ('#include "exult.h"\n', '#include "exult.h"\n#include "scout_hook.h"\n'),

    ("		// Get current time.\n		const uint32 ticks = SDL_GetTicks();\n", "		Scout::loop_begin();\n		// Get current time.\n		const uint32 ticks = SDL_GetTicks();\n"),
    ("		// Lerping stuff...\n", "		Scout::tick_end();\n		const bool scout_dirty = gwin->is_dirty() || gwin->is_lerping_enabled();\n		// Lerping stuff...\n"),
    ("		// update mousecursor appearance if needed\n", "		Scout::paint_end(scout_dirty);\n		// update mousecursor appearance if needed\n"),
    ("		gwin->rotatecolours();\n\n		if (!gwin->show() &&          // Blit to screen if necessary.\n			Mouse::mouse_update) {    // If not, did mouse change?\n			Mouse::mouse->blit_dirty();\n		}\n",
     "		gwin->rotatecolours();\n\n		const bool scout_shown = gwin->show();\n		if (!scout_shown && Mouse::mouse_update) {\n			Mouse::mouse->blit_dirty();\n		}\n		Scout::show_end(scout_shown);\n"),
])
sub("audio/AudioMixer.cc", [
    ('#include "AudioMixer.h"\n', '#include "AudioMixer.h"\n#include "../scout_hook.h"\n'),
    ("	mixer->MixAudio(mixer->internal_buffer.data(), len);\n", "	Scout::audio_begin();\n	mixer->MixAudio(mixer->internal_buffer.data(), len);\n	Scout::audio_end();\n"),
])

# NOTES: Ultima VII on the Tanmatsu

State: scouted on 2026-12-26 (`SCOUT.md`): go with small cuts. No port code. Data staged for the card in
`~/scout-data/sdcard/ultima7/`.

## The human's answers
- None yet. Open: 400x240 doubled as the default picture; whether to ship without sound effects at first.

## Lessons for the skill
- Exult 1.12.1 (Ultima VII, both parts) is a go on paper: 32-bit heap 6.3 MB at the start, 14.7 MB peak in Britain, 1.71 MB of RV32 code without scalers, a 400x240 redraw 0.9 M host instructions. Source: SCOUT.md. Badge: no. Belongs: choosing.md, "Worked examples".
- A scout that measures only the start and one town misses growth: a scripted teleport tour of 81 places took the heap from 14.7 to 27.5 MB, and named the block that grows (terrain tables, 6.5 MB). Source: scout/scripts/tour.txt, scout/sites.py. Badge: no. Belongs: choosing.md, "Build natively first".
- Count bytes read as well as instructions: Exult asks for 164 MB at a start for 18 MB of game data, because each seek refills an 8 KB stream buffer. Replaying the strace log through an LRU block cache says what a cache would save (47 MB with 1 MB) before anyone writes it. Source: scout/iocache.py. Badge: no. Belongs: storage-memory.md, "Read speed".
- Heap of the engine alone in a 32-bit build: link with `-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free -static-libstdc++`; SDL and X11 in shared libraries are then not counted. Source: scout/link-hook.sh, scout/hook/scout_hook.cc. Badge: no. Belongs: choosing.md, "Build natively first".
- valgrind had no 32-bit callgrind on this host; a SIGPROF handler with `backtrace()` in the scout hook gave the profile. Source: scout/hook/scout_hook.cc, `on_prof`. Badge: no. Belongs: choosing.md, "Scouting an emulator: PicoDrive, and the method".
- openSUSE without autoconf-archive: autoreconf fails with "undefined or overquoted macro: dnl", which names the wrong line. The missing `ax_*.m4` files in the project's `m4/` fix it. Source: scout/build.sh. Badge: no. Belongs: choosing.md, "Build natively first".
- A fade that draws as fast as it can looks like load cost: Exult's load fell from 5,700 to 480 M instructions with `disable_fades`. Switch fades off before measuring a load. Source: host runs `prof`, `prof2`. Badge: no. Belongs: choosing.md, "Build natively first".

# NOTES: Ultima VII on the Tanmatsu

State on 2026-12-26: scouted (`SCOUT.md`: go with small cuts), then the port started. The first builds link, debug and
release, without sound. Their PC tests pass. Nothing has run on a badge yet. The owner's card has the data in
`/sd/ultima7`; the staged copy is in `~/scout-data/sdcard/ultima7/`.

## The human's answers
- Go (2026-12-26).
- 400x240, doubled to fill the panel, is the default picture.
- The first version may ship without sound effects.
- Music is wanted, from Exult's own OPL synthesizer.

## How it is built
- `components/exult/exult` is Exult 1.12.1, unchanged. `tools/prepare_engine.py` copies the parts that the game needs,
  applies `components/exult/patches/*.patch` (each must fit exactly) and lists the files to compile. The badge build
  and the PC build both use it.
- Patches: `1-memory` (terrain tables: 4 bytes a tile, and unused ones are freed), `2-files` (the port's streams,
  checksums only without `no_crc`, no second try in upper case on FAT), `3-measure` (marks for the scripted run, and a
  getter for the conversation).
- `MEMORY_CUTS=0` builds without `1-memory`, to compare on the badge.
- Port files that use the engine's classes know no ESP-IDF: they call `port/u7_sys.h`, which `u7_tanmatsu.cpp` and
  `u7_picture.c` have on the badge and `tools/host/pc_sys.cc` on the PC.
- A test script (`port/u7_script.cc`) runs inside the engine's own event loops, on the PC and, in a debug build, on the
  badge from `/sd/ultima7/test/script.txt`. `cost` in its lines is milliseconds on the badge and millions of
  instructions on the PC: the two for one script give the badge's rate.

## Measured (PC, 32-bit, 400x240, no sound, no fades; heap is the engine's own)
| What | With `1-memory` | Without |
|---|---|---|
| Heap after the start, Trinsic | 6.9 MB | 7.3 MB |
| Britain by day, a walk and a run, peak | 14.2 MB | 16.5 MB |
| 16 places over the map, twice, peak | 16.7 MB | 22.0 MB |
| Ground and things at those places, and after a load | 33 equal numbers of 33 | |

The heap has the 1 MB file cache in it, and not the pictures for the panel (about 0.4 MB) or the game's stack (256 KB).

| What | Million instructions |
|---|---|
| Start without checksums (Black Gate, Serpent Isle) | 954, 981 (the scout's: 3,100 to 3,600) |
| One full picture: Trinsic, Britain | 1.5, 0.9 |
| A picture to the panel, with the PC's stand-in for the colour conversion | 0.7 at most |
| Dearest single tick in the walks (the map's next part is read) | 262 |
| Save, load | 258, 719 |

Files at the start: 31 MB read in 2,240 reads (Black Gate), 40 MB in 2,800 (Serpent Isle). The scout counted 164 MB.
SHAPES.VGA alone is 19 MB of it, 8.8 MB of it different blocks: a second pass comes too late for the 1 MB cache.
On the PC 4,382 names were not there; most are the second tries in upper case, which the badge build leaves out.

App: debug 2,372,736 bytes, release 2,193,152 bytes, limit 3,276,800.

## Tested on the PC, by script, screenshots looked at
Both games: start, walk, a conversation with chosen answers to its end, save, load. The Black Gate also: title, menu, a
new game with a typed name, a saved game with a typed name, the inventory, combat mode (no enemy was near), Exult's own
menu. The whole intro film ran to its end once; nobody looked at it.

Not tested: a fight, spells, a dungeon, a full party, the end films, Serpent Isle's towns, 320x200 in this build, the
keys and the mouse of the badge, sound, and all that runs only on the badge (`u7_tanmatsu.cpp`, `u7_picture.c`, the SDL
layer, the file cache on FAT).

## Next
1. First badge run: `bg-walk.txt` as `/sd/ultima7/test/script.txt`, with a config that has no intro and no fades, in the
   build without `1-memory` and in the one with it. The log is `/sd/ultima7/ultima7-log.txt`. The rate is badge
   milliseconds divided by the PC's millions, line by line.
2. The start's reads, if the card makes it slow.
3. Sound: Exult's OPL synthesizer and speech on core 1. `port/sdl2_audio.c` says "no device" now.
4. Serpent Isle on the badge.

## Lessons for the skill
- Exult 1.12.1 (Ultima VII, both parts) is a go on paper: 32-bit heap 6.3 MB at the start, 14.7 MB peak in Britain, 1.71 MB of RV32 code without scalers, a 400x240 redraw 0.9 M host instructions. Source: SCOUT.md. Badge: no. Belongs: choosing.md, "Worked examples".
- A scout that measures only the start and one town misses growth: a scripted teleport tour of 81 places took the heap from 14.7 to 27.5 MB, and named the block that grows (terrain tables, 6.5 MB). Source: scout/scripts/tour.txt, scout/sites.py. Badge: no. Belongs: choosing.md, "Build natively first".
- Count bytes read as well as instructions: Exult asks for 164 MB at a start for 18 MB of game data, because each seek refills an 8 KB stream buffer. Replaying the strace log through an LRU block cache says what a cache would save (47 MB with 1 MB) before anyone writes it. Source: scout/iocache.py. Badge: no. Belongs: storage-memory.md, "Read speed".
- Heap of the engine alone in a 32-bit build: link with `-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free -static-libstdc++`; SDL and X11 in shared libraries are then not counted. Source: scout/link-hook.sh, scout/hook/scout_hook.cc. Badge: no. Belongs: choosing.md, "Build natively first".
- valgrind had no 32-bit callgrind on this host; a SIGPROF handler with `backtrace()` in the scout hook gave the profile. Source: scout/hook/scout_hook.cc, `on_prof`. Badge: no. Belongs: choosing.md, "Scouting an emulator: PicoDrive, and the method".
- openSUSE without autoconf-archive: autoreconf fails with "undefined or overquoted macro: dnl", which names the wrong line. The missing `ax_*.m4` files in the project's `m4/` fix it. Source: scout/build.sh. Badge: no. Belongs: choosing.md, "Build natively first".
- A fade that draws as fast as it can looks like load cost: Exult's load fell from 5,700 to 480 M instructions with `disable_fades`. Switch fades off before measuring a load. Source: host runs `prof`, `prof2`. Badge: no. Belongs: choosing.md, "Build natively first".
- An engine with a stream factory (Exult: `U7set_istream_factory()`) takes a block cache without a change to any reader. Start-up reads fell from 164 MB to 31 MB with 1 MB of 4 KB blocks and a read-ahead of 4. Source: components/exult/port/u7_files.cc. Badge: no. Belongs: storage-memory.md, "Read speed".
- A test script that stands between the engine and `SDL_PollEvent()` (`-DSDL_PollEvent=u7_poll_event`) also runs in conversations, menus and films, where a hook in the main loop stands still. That was why the scout's clicks missed the conversations. Source: components/exult/port/u7_script.cc. Badge: no. Belongs: diagnostics.md, tests on the host.
- One `cost()` call that is milliseconds on the badge and instructions on the PC lets one script measure both, so the rate for this engine comes from a division. Source: components/exult/port/u7_sys.h. Badge: no. Belongs: choosing.md, the rate.
- A patched copy that one script makes for both the badge build and the PC build keeps the two the same code; CMake's `string(REPLACE)` patches cannot be used by a PC build. Source: tools/prepare_engine.py. Badge: no. Belongs: scaffold.
- An SDL shim without `SDL_TEXTINPUT` works until a player must type a name: Exult takes letters for the hero's name and for saved games only from that event. The BSP's keyboard events have the character. Source: components/exult/port/sdl2_events.c, `push_text()`. Badge: no. Belongs: the SDL 2 shim.
- `git submodule add --reference` fails with a shallow sibling. Clone with `--depth 1 -b <tag>`, `git submodule add` the existing folder, `git submodule absorbgitdirs`, and `shallow = true` in `.gitmodules`. Badge: no. Belongs: scaffold.
- A film or a fade makes every measured number depend on the PC: with the intro in it, a start was 43,900 M instructions instead of 954 M. Test configs skip both. Source: tools/host/run.py. Badge: no. Belongs: choosing.md.
- To see whether a memory cut loses anything, play one script in both builds and compare a number made from the ground and the things around the hero at 16 places, twice. Source: tools/host/tests/bg-sums.txt. Badge: no. Belongs: diagnostics.md.

# NOTES: Ultima VII on the Tanmatsu

State on 2026-12-26: scouted (`SCOUT.md`: go with small cuts), then the port started. The debug and
release builds link. Music, speech and reading the map ahead work on the PC, and all 13 PC tests pass. Nothing has run on
a badge yet. The owner's card has the data in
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
- `4-map` reads the next part of the map a bit at a time, and makes the search for a shape and its data short. See "The
  pause at the border of a map part".
- Sound: `port/sdl2_audio.c` is SDL's audio device. port-kit's audio task on core 1 calls Exult's mixer at 22050 Hz
  stereo and doubles it to the codec's 44100 Hz. The OPL synthesizer (`FMOpl`) runs inside the mixer, so it is on core 1
  too. The game's core only opens a track or a speech sample. Sound effects are off in the first config.
- `MEMORY_CUTS=0` builds without `1-memory`, to compare on the badge.
- Port files that use the engine's classes know no ESP-IDF: they call `port/u7_sys.h`, which `u7_tanmatsu.cpp` and
  `u7_picture.c` have on the badge and `tools/host/pc_sys.cc` on the PC.
- A test script (`port/u7_script.cc`) runs inside the engine's own event loops, on the PC and, in a debug build, on the
  badge from `/sd/ultima7/test/script.txt`. `cost` in its lines is milliseconds on the badge and millions of
  instructions on the PC: the two for one script give the badge's rate.

## Measured (PC, 32-bit, 400x240, no fades; heap is the engine's own)
| What | With `1-memory` | Without |
|---|---|---|
| Heap after the start, Trinsic | 6.9 MB | 7.3 MB |
| Britain by day, a walk and a run, peak | 14.2 MB | 16.5 MB |
| 16 places over the map, twice, peak | 16.7 MB (17.8 MB with sound and `4-map`) | 22.0 MB |
| Ground and things at those places, and after a load | 33 equal numbers of 33 | |

The heap has the 1 MB file cache in it, and not the pictures for the panel (about 0.4 MB) or the game's stack (256 KB).

| What | Million instructions |
|---|---|
| Start without checksums (Black Gate, Serpent Isle) | 954, 981 (the scout's: 3,100 to 3,600) |
| One full picture: Trinsic, Britain | 1.5, 0.9 |
| A picture to the panel, with the PC's stand-in for the colour conversion | 0.7 at most |
| Dearest single tick in the walks before `4-map` (Britain's part of the map, read at once after a jump) | 262 |
| Save, load | 258, 719 |

Files at the start: 31 MB read in 2,240 reads (Black Gate), 40 MB in 2,800 (Serpent Isle). The scout counted 164 MB.
SHAPES.VGA alone is 19 MB of it, 8.8 MB of it different blocks: a second pass comes too late for the 1 MB cache.
On the PC 4,382 names were not there; most are the second tries in upper case, which the badge build leaves out.

### The rate
There is no rate for this engine yet. Two were measured on the badge for other programs: **4.0 ms** for a million PC
instructions (an emulator core in plain C) and **12.2 ms** (Grim Fandango, a C++ engine with much data in PSRAM). Every
badge time below is an estimate with both ends, until the first run of this port replaces them.

| What | Million instructions | Badge, estimated |
|---|---|---|
| Start | 954 to 981 | 3.8 to 12.0 s, and the card's reads |
| One full picture | 0.9 to 1.5 | 4 to 18 ms |
| Save, load | 258, 719 | 1.0 to 3.1 s, 2.9 to 8.8 s |

### Sound (PC, on the audio thread)
| What | Million instructions a second | Core 1, estimated |
|---|---|---|
| Silence (the synthesizer runs all the same) | 14 to 15 | 6 to 18 % |
| Music, or music and speech | 17 to 22 | 7 to 27 % |
| Dearest block of 512 frames (11.6 ms of sound) | 0.48 | 1.9 to 5.9 ms |

To start a track costs the game's core 1 to 2 million, a speech sample 1 to 6.5 million. With sound the heap after the
start is 7.1 MB. Music and speech together reach full scale: at most 46 samples a second of the test's sound are cut
off, in 44,100 pairs. Nobody has listened to it. The spectrum shows notes and speech without gaps. Track 3 of The Black Gate does not
start (`start_music()` says no); the reason was not looked for. Its other tracks in the test do.

### The pause at the border of a map part
The map has 144 parts of 256x256 tiles. Exult read one at once, when the picture touched it. Now `Game_map::read_ahead()`
takes 1 million instructions (8 ms on the badge) from each turn of the main loop as soon as a part is nearer than 48
tiles to the picture. A glide over the borders round Britain at 20 tiles a second, faster
than the hero walks (`tools/host/tests/bg-far.txt`), in million instructions:

| | Before | After | Badge after, estimated |
|---|---|---|---|
| Dearest tick on the way north into Britain | 90 | no part read at once in four runs; see below | |
| Dearest tick on the way east | 49 | as above | |
| One bit of reading ahead | | 2.5 at most | 10 to 31 ms |
| Arriving in Britain by a jump (moongate, load): read at once, as before | 262 | 204 | 0.8 to 2.5 s |

The test build logs each part that is read at once and each tick above 15 million. In those four runs the parts were read
at once only at the start, after the jump and after the load. Six ticks of 20 to 64 million were left on the way, mostly close to 31.5 or twice that. They are not the map; most likely it is people who look for their
way, but that was not proven. On the badge one would be 0.1 to 0.8 s.

What a player reaches before it is ready is read at once, so nothing is missing; on a badge at the
slow end that can happen to someone who runs. The faster search alone took a fifth to a quarter off the jumps.
Ground and things at the 16 places, twice, and after a load are the same with and without `4-map` (33 of 33). The price
is memory: up to 3.0 MB more at the border itself, and nearly the same peak once the player has been there (15.9 MB
in both).

Core 1 does not read the map. The engine's objects, its shape cache and its file streams have no locks, and the
main loop can give the time.

App: debug 2,382,928 bytes, release 2,199,408, without `1-memory` 2,383,152; limit 3,276,800.

## Tested on the PC, by script, screenshots looked at
Both games: start, walk, a conversation with chosen answers to its end, save, load. The Black Gate also: title, menu, a
new game with a typed name, a saved game with a typed name, the inventory, combat mode (no enemy was near), Exult's own
menu. The whole intro film ran to its end once; nobody looked at it.

Not tested: a fight, spells, a dungeon, a full party, the end films, Serpent Isle's towns, 320x200 in this build, the
keys and the mouse of the badge, how the sound sounds, and all that runs only on the badge (`u7_tanmatsu.cpp`, `u7_picture.c`, the SDL
layer, the file cache on FAT).

## Next
1. First badge run: `bg-walk.txt` as `/sd/ultima7/test/script.txt`, with a config that has no intro and no fades, in the
   build without `1-memory` and in the one with it. The log is `/sd/ultima7/ultima7-log.txt`. The rate is badge
   milliseconds divided by the PC's millions, line by line. `sound:` lines give core 1's share.
2. The stack of the audio task (12 KB) and the first notes after a pause: only the badge can say.
3. The start's reads, if the card makes it slow.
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
- A pause at a map border can be removed without a second thread: read the next part in small steps from the main loop, finish it at once when it is needed sooner, and say "not read" until it is whole. After that Exult read no part at once at a border; the dearest bit is 2.5 million instructions, where it was 90 at once. A hook that runs at each 16 tiles (`cache_out()`) first undid it: look for who else touches the half-read part. Source: components/exult/patches/4-map.patch, tools/host/tests/bg-far.txt. Badge: no. Belongs: references on stalls.
- Look at the profile before splitting work: half of the time of reading Exult's map was one `std::map` search for a shape. A table of the 2,048 last answers and one of pointers took a fifth to a quarter off. Source: tools/host/profile.py. Badge: no. Belongs: references on speed.
- `backtrace()` in a SIGPROF handler crashed in a 32-bit build here; following the frame pointers (`-fno-omit-frame-pointer`) works. Block SIGPROF in the audio thread, or it is in the profile. Source: tools/host/pc_sys.cc. Badge: no. Belongs: choosing.md.
- To compare two builds by what is around the hero, first read all that the count looks at. A build that reads ahead has more there, which looks like a fault. Source: port/u7_script.cc, `sum()`. Badge: no. Belongs: testing on the PC.

# NOTES: Ultima VII on the Tanmatsu

State on 2026-12-27: both games run on the badge by script, in the debug build and (The Black Gate) the release build.
Nobody has played either with the keys yet. "Second badge slot" has the numbers.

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

### On the badge (2026-12-26, nine runs, debug build, `bg-walk.txt` and `bg-start.txt`)
The rate is **6 ms** for a million PC instructions in drawing (between the 4.0 of an emulator core and the 12.2 of Grim
Fandango), and 23 ms in reading a part of the map, card reads included.

| What | Badge | PC, million |
|---|---|---|
| One full picture, Trinsic and Britain | 9.0 and 5.4 ms | 1.51 and 0.91 |
| A tick, mean in the walks | 0.6 to 1.8 ms | 0.05 to 0.11 |
| Paint while walking or running, mean (dearest) | 1.1 to 2.3 ms (9.2) | |
| Turns of the main loop a second while walking | 73 to 90 | 98 |
| Dearest tick in the walks | 377 ms (Trinsic), 268 ms (Britain) | |
| One bit of reading ahead, dearest | 131 ms: the card, not the 8 ms that were meant | 2.5 |
| A jump to Britain, four map parts at once | 3.1 s | |
| Sound on core 1, for a second | 52 (silence) to 121 ms; dearest block 7.5 of 11.6 ms | 17 to 22 |
| Start with a new game | 52 s, with `5-badge` 32 s | |
| Start with the last game | 40 s before `5-badge`; not measured after | |
| Save, load | 15 s, 31 s (load before `5-badge`) | 258, 719 |
| Least free PSRAM in all of it | 17.7 MB; internal 235 KB | |

What the runs showed:
- Run 1 crashed at the first map part. The toolchain's libstdc++ gives each `shared_ptr` a FreeRTOS mutex, one block of
  internal memory for each object on the map. Fixed with `_GLIBCXX_HAVE_ATOMIC_LOCK_POLICY` (CMakeLists.txt) and
  `heap_caps_malloc_extmem_enable(0)`. The first fixes the mutexes; the second keeps small blocks in PSRAM.
- The define has a price: `std::filesystem::directory_iterator` may crash (homm2 build 4). Exult has one, in
  `Game_window::MakeEmergencySave()`. Not tested here; it must go before a release.
- Runs 2 to 4 crashed in `read_npcs()`: the start that was cut off had left the files of a new game, and Exult read them
  as saved ones. That can happen to any player. `5-badge` now makes a new game of files without `gamewin.dat`.
- `U7exists()` answered with a C++ exception when a file was not there: 20 of the 52 seconds. `5-badge` asks the card.
- With `char` unsigned, health and food below zero were read wrong (`actorio.cc`). Fixed in `5-badge`; found by reading.
- What is left of a start is the card: 61 % of the time is waiting for it, 209 files are written for a new game. Saves
  and loads open 460 and write 200 small files. Keeping `gamedat` in memory (17 MB are free) and on the card as one
  file is the next step.
- The build without `1-memory` crashed in its two runs before the mutexes were found, and was not run again.
- The microphone heard the intro of the release build at -36 to -40 dB against -54 to -59 dB of the silent room. The
  peaks (694, 781, 876, 1041, 1170, 1387, 1560 Hz) are notes of the PC's sound file: no octave shift.

### Sound (PC, on the audio thread)
| What | Million instructions a second | Core 1, estimated before the badge run |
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

| | Before | After | Badge after, estimated before the run |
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

App (27 December, with `9a-error`): debug 2,357,200 bytes, release 2,172,448, release with the script 2,187,120; limit 3,276,800.
A fresh clone with its submodules from their public addresses builds the release with the steps of the workflow.

## Tested on the PC, by script, screenshots looked at
Both games: start, walk, a conversation with chosen answers to its end, save, load. The Black Gate also: title, menu, a
new game with a typed name, a saved game with a typed name, the inventory, combat mode (no enemy was near), Exult's own
menu. The whole intro film ran to its end once; nobody looked at it.

Not tested: a fight, spells, a dungeon, a full party, the end films, Serpent Isle's towns, 320x200 in this build, the
keys and the mouse of the badge, how the sound sounds to a person, and Serpent Isle on the badge.

## After the first badge runs (PC; the badge numbers are in "Second badge slot")

### The running game and the saves (`port/u7_files.cc`, `6-keep`, `7-file-size`)
- The running game (`gamedat`, 200 files) is in memory, and on the card one file, `gamedat/game.u7r`, written at a
  save and at a load, not at the start of a new game. A saved game is one file too, always the plain form; the zip form can
  still be loaded.
- **Not a rename.** FatFs's `f_rename()` writes the new name, removes the old one and only then syncs, so a cut in
  between can leave two names for one chain of clusters; to remove one frees the other's. Instead: write `NAME.new` with a
  checksum at its end, sync, write `NAME`, remove `NAME.new`. At the next start a whole `NAME.new` is written to `NAME`
  again, and a cut-off one is removed.
- `tools/host/cut_test.py` stops the program at a step on the card, starts it again and looks whether the older or the
  newer game is there, whole: The Black Gate and Serpent Isle, over an older save and for the first one, 0 failed. It
  stops between two writes; a write that the card did in part, or a damaged FAT, is not in this test.
- The emergency save (an error in the engine) writes saved game 0 and leaves the others and the running game: tested in both.
- A full card: "Saving game failed!", the game goes on and the older save stays (`bg-full.txt`).
- "Loading..." and "Saving Game" are on the screen while it works.

| Million instructions, or as named | Before | Now |
|---|---|---|
| Start with a new game, The Black Gate | 975 | 408 |
| Read from the card at that start, by the game's thread | 31.2 MB | 4.3 MB in 260 reads |
| Load | 697 to 719 | 190 to 240 |
| Save | 258 | 57 to 60 |
| Files opened by a load and a save | 460 | about 13 |

### The longest steps
- **Exceptions.** The toolchain's libgcc looks for the place of a throw by reading all of `.eh_frame`, about 30 to 45 ms
  each on the badge. The turns that took 377, 268 and 456 ms there have 4, 4 and 12 exceptions on the PC, all from
  `U7exists()`; `5-badge` came after those runs and takes them away. `port/u7_unwind.c` makes a sorted index once, for all
  others. Checked with the badge program's own `.eh_frame` (7,880 functions, 5,195 of 5,195 with C++ data right) and by
  `tools/host/test_unwind.cc`. The badge confirmed the cost: "Second badge slot".
- **SHAPES.VGA** (7.3 and 8.8 MB) is read into memory by a thread on core 1 during the start. A step of reading ahead did
  up to 16 scattered card reads for it; now 4 at most in the walks, and most do none. On the PC the copy
  is ready at once; on the badge it shares the card with the start, and may make that longer. When less than 8 MB
  would be left the copy is not made, and it is given back when less than 4 MB are free. All three ways give the same sums.
- **Music.** `isSequencePlaying()` waited until the synthesizer had read its messages, and that one is silent for a quarter
  of a second before a new track: the game stood still for 138 ms in one turn. `8-music-wait` works the answer out.
- **People with no way to go.** A search without a result looked at up to 8,549 tiles in one turn (117 million). One with a
  result needed 544 at most (114 searches; 35 more had none). `9-path-limit` stops at 2,000, and at 10,000 for the player's own way. A way
  that needs more than 2,000 is not found any more; none was seen in the tests.
- What is left above 15 million in walks: those searches (15 to 30 million), and a jump or a load, which read four map
  parts at once (200 to 330 million).
- Many "long ticks" of the PC build are waiting in a loop, which counts as instructions there. The log now has the time too.

### Exult's data files
`tools/make_flx.sh` makes the three files from the submodule, byte for byte those used so far. They are **not** in the
package. Exult gives its source tree out under GPL-2.0, but its FAQ says that the longer intro of Serpent Isle was restored
from material of its artist. A search for 32-byte pieces found 20 of 157 source files with pieces of the
games' own files (a few of them one piece in 40, which may be chance); faces of the companions are in it whole, and nearly all of the intro's music. `meditown.mid` was given to Exult
by permission, and the origin of `mtgm.mid` is not stated. Whether to ship them is the owner's decision.

### Serpent Isle
The same scripts as for The Black Gate: `si-start`, `-menu`, `-walk`, `-talk`, `-town`, `-fight`, `-far`, `-sums`, `-save`,
`-sound`, and `cut_test.py --game si`. The opening scene must be played to its end first: before that the player cannot walk, and the
first versions of the tests passed without a step. The command `moved` now looks at that. Sums at 12 places, twice, and
after a load are the same with and without `1-memory` (25 of 25). `si-new` (typing a name) and a real enemy are not tested.

### Memory (engine's heap, PC, 32-bit, with the 1 MB cache and SHAPES.VGA)
| Peak | `1-memory` | Without |
|---|---|---|
| 16 places, The Black Gate | 25.6 MB | 31.4 MB |
| 12 places, Serpent Isle | 25.3 MB | 30.8 MB |

## Second badge slot (2026-12-27, commit 8b328d7)
Seven runs, no crash that was not asked for. Sources: `host/slot2/*/log.txt` (not in git).

| | First slot, debug | Now, debug | Now, release with the script |
|---|---|---|---|
| Start with a new game, films skipped | 32 s | 22.1 s | 21.2 s |
| Start with the last game | 40 s | 25.0 and 15.3 s | 25.3 s |
| Save | 15 s | 1.2 to 2.0 s | 1.3 s |
| Load | 31 s | 1.6 to 3.5 s | 1.3 to 1.6 s |
| Longest turn while walking, Trinsic, Britain | 377, 268 ms | 94, 56 ms | 94, 55 ms |
| One bit of reading ahead, dearest | 131 ms | 102 ms | 104 ms |
| A jump to Britain | 3.1 s | 3.3 s, 1.6 s of it a wait in the picture | 3.1 s |
| One exception, without and with the index | | 31.3 and 0.4 ms | 30.7 and 0.4 ms |
| Least free PSRAM | 17.7 MB | 8.0 MB, with SHAPES.VGA in memory | not recorded; heap at most 25.5 MB |

- **The cost of exceptions is confirmed**: 31 ms each, 0.4 ms with the index, which takes 16 ms to make. The turn at
  1055,2224 fell from 377 to 94 ms; that this is all due to exceptions is not separately shown.
- Reading ahead still has steps of 100 ms, though `SHAPES.VGA` is in memory. 28 card reads were left in the Trinsic walk.
- SHAPES.VGA takes 3.1 to 3.7 s to read on core 1. The memory limit that gives it back was not reached.
- The sums of the 16 places, twice, and after a load are those of the PC (33 of 33), in the release build.
- **Emergency save**: an error in the engine at 1000,1260 left saved game 0; the next start had the running game at
  950,2200, saved game 0 loaded at 1000,1260 and saved game 1 at 950,2200. The error screen says only "The game
  stopped with an error." and waits for a key: it should say that the game was saved, and where.
- **Serpent Isle**, first run: start 15.2 s, the opening conversation to its end, a town, a walk of 60 tiles and a run. Longest turn while walking 60 ms,
  306 ms in the opening scene. A full picture 7.5 ms. At least 12.0 MB PSRAM free.
- Sound: 33 to 117 ms of core 1 a second, dearest block 6.8 of 11.6 ms.
- A first run with the player's settings had the intro film in it (it ended by itself, start-up 169 s) and the
  opening scene, in which the hero does not walk: the tests need `skip_splash`, `skip_intro` and `disable_fades` in `exult.cfg`.
- The plain release build was started once with the player's settings: music at -36 to -43 dBFS against -60 of the quiet
  room. Its picture was not seen: the camera was in the dark.

## After the second slot (PC only)
- **Error screen** (`9a-error`): says what went wrong, that the game was saved as "Crash Save", and how to load it; or that it could
  not be saved. It goes back to the launcher after 120 s without a key, 20 s in the debug build. The way it describes was
  followed by script on the PC, from the menu to the loaded game. Found on the way: an exception with `errno` 0 ended the app as if all were well,
  and one that is not Exult's own (no memory) ended without a save. Both now save and show the screen. The screen itself is
  badge code (`main/main.c`); see the third badge slot.
- **Reading ahead**: `U7CHUNKS` (1.5 MB) and the 144 `U7IFIX` files (0.5 MB) are in memory like `SHAPES.VGA`. Card reads in the
  walk in Trinsic: 2, for the music, where it was 28; in reading ahead none, in both games. Cost: 2 MB of memory, so
  about 6 MB should be the least free (8.0 measured before). `SHAPES.VGA` is still given back below 4 MB.
- The PC build now asks for files as the badge does (`U7_ONE_CASE`, lower-case names). A recursion without end in a new shortcut was found by reading;
  the old PC build did not run that code.
- Exult's Android package 1.12.1 (SourceForge) has the three data files, byte for byte those that `tools/make_flx.sh` makes.
  README sends the player there. `innoextract` cannot open the Windows installer.

## Third badge slot (2026-12-27, f294fe5)
Debug build, `bg-walk` and the emergency save; then the plain release build once.

| | Second slot | Now |
|---|---|---|
| One bit of reading ahead, dearest | 102 ms | 12 ms |
| Card reads in the Trinsic walk, by the game's thread | 28 | 2 (music) |
| Longest turn while walking, Trinsic, Britain | 94, 56 ms | 79, 96 ms |
| A jump to Britain | 3.3 s | 2.6 s |
| Start with a new game, with the last game | 22.1, 25.0 s | 25.4, 28.1 s |
| Save, load | 1.3, 1.6 s | 1.3, 1.6 s |
| Least free PSRAM | 8.0 MB | 6.3 MB |

- The start is 3 s longer: the files that are kept share the card with it (`SHAPES.VGA` took 10.8 s, 3.6 s before).
- The longest turns are no card reads now. The one of 96 ms in Britain was not looked into; people who look for a way is a guess.
- The error screen came, stayed about 20 s and went to the launcher with nobody there. In the release build the time is 120 s; that was not waited for.
- Pictures of the panel without a camera: over JTAG, `halt`, the BSP's `mipi_dpi_panel`, its `cur_fb_index` and `fbs`, `dump_image`, `resume` (768,000
  bytes in about 10 s). The release build's first menu is on the panel, upright and in the right colours, as in the PC build. Music at -36 dBFS.
- One run was lost: `badgelink fs mkdir` timed out, the upload after it failed, and the app sat in its menu.

## Before a publication
- History: no home folder of a user, no session line, no mail address except in the commits' author, no game file, no file
  over 58 KB. Older commits name a folder `~/scout-data` in SCOUT.md and NOTES.md; the current ones do not.
- Not tried by hand: the list in README.md, "Not tried yet".

## Next
1. Done on 2026-12-27: the owner played it with a USB mouse; sound, picture and mouse are great, in their words. Left: the badge's keys alone, typing a name.
2. The owner's decision about the three data files.
3. The turn of 96 ms in Britain; the 3 s that the start got longer.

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
- Each `shared_ptr` costs a FreeRTOS mutex in internal memory with this toolchain. An engine with thousands of objects dies of it with "Allocation of 92 bytes failed" while 25 MB of PSRAM are free. `-D_GLIBCXX_HAVE_ATOMIC_LOCK_POLICY=1` for the C++ files, but not together with `directory_iterator`. Source: host/badge run 1, components/exult/CMakeLists.txt. Badge: yes. Belongs: toolchain.md.
- `heap_caps_malloc_extmem_enable(0)` at run time does what `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=0` does, without building everything again. Source: port/u7_tanmatsu.cpp. Badge: yes. Belongs: memory.
- After a crash in the first start, look at what the first start left on the card: the next three crashes were its half-made files, not the first fault. Source: runs 2 to 4. Badge: yes. Belongs: symptoms on crashes.
- "Is there a file" answered by an exception costs about 45 ms each on the badge: `linear_search_fdes` in the profile. Source: patches/5-badge.patch, 52 to 32 s of start. Badge: yes. Belongs: 6-slow.md.
- `CMAKE_CONFIGURE_DEPENDS` on the patches of a folder does not see a new patch: name the folder too, and look for the change in the built tree before a badge run. It cost two runs. Source: components/exult/CMakeLists.txt. Badge: yes. Belongs: patching.md.
- Cost on the PC says nothing about many small files on FAT: a save of 258 million instructions took 15 s, not 1 to 3. Count opened and written files, at 20 to 60 ms each. Source: host/badge run 5. Badge: yes. Belongs: choosing.md.
- C++ exceptions cost 30 to 45 ms each with this toolchain, wherever they are caught: libgcc reads the whole `.eh_frame` for each frame of the stack. A sorted index made once, put in with `-Wl,--wrap=_Unwind_Find_FDE`, does without an engine change: 31 to 0.4 ms. Source: components/exult/port/u7_unwind.c, tools/host/test_unwind.cc. Badge: yes. Belongs: 6-slow.md, and a part for the port kit.
- FatFs's rename is not one step: a power cut in it can leave two names for one cluster chain. Write a new file with a checksum, sync, write the real one, remove the new one; repair at the next start. Source: components/exult/port/u7_files.cc, ff.c. Badge: no. Belongs: storage-memory.md, saves.
- A test for power cuts is cheap on the PC: count the writes and removals, stop the program at step N, start it again, for each N. Source: tools/host/cut_test.py. Badge: no. Belongs: diagnostics.md, tests on the host.
- An engine that keeps its running game as hundreds of small files wants them in memory and as one file on the card. Source: components/exult/port/u7_files.cc. Badge: no (the slow save: yes). Belongs: storage-memory.md.
- Look for `file_size()` helpers that read the whole file, and for "is it playing?" that waits for the audio thread. Both were in Exult. Source: patches 7 and 8. Badge: no. Belongs: 6-slow.md.
- A PC instruction count takes waiting in a loop for work. Log the time next to it. Source: port/u7_script.cc. Badge: no. Belongs: choosing.md, the rate.
- A test that walks must check that the hero moved. Two of ours passed while the opening scene held the player still. Source: `moved` in port/u7_script.cc. Badge: no. Belongs: diagnostics.md.
- `timeout` on a test runner ends the runner, not the game it started; one ran on for an hour. An SDL program can take SIGTERM as a quit request that a hung loop never reads. Badge: no. Belongs: diagnostics.md.
- An error screen that waits for a key stops an unattended test. Give the scripted build a time limit there, or have `badge_recover` and the matching ELF ready. Source: host/slot2/crash1. Badge: yes. Belongs: 3-verify.md.
- Measure with the test's settings, and put the player's back after: the player's settings played a film of 2.5 minutes and an opening scene that holds the hero. Source: host/slot2/film-log.txt. Badge: yes. Belongs: 3-verify.md.
- 200 small files of a game in one container: save 15 to 1.3 s, load 31 to 1.6 s on the badge. Source: port/u7_files.cc. Badge: yes. Belongs: storage-memory.md.
- badgelink deletes a file in about half a second: 151 took 79 s. Source: second slot. Badge: yes. Belongs: badgelink.
- Let the PC build take the badge's paths through the code (one case of file names, no folder `patch`), or a fault in them waits for the badge. Source: tools/host/build.py. Badge: no. Belongs: diagnostics.md, tests on the host.
- An error screen should say what was saved and how to get it back, and go to the launcher by itself. An engine's error code can be 0. Source: patches/9a-error.patch, main/main.c. Badge: no. Belongs: port kit, the fatal screen.
- When an engine's own data may not be in the app, look in its Android package: a zip that any player can open. Source: README.md. Badge: no. Belongs: releasing.
- The panel's own picture over JTAG, in any build, with the camera dark: read `mipi_dpi_panel` (symbol of the BSP) from the ELF, take `cur_fb_index` and `fbs[]` of `esp_lcd_dpi_panel_t` (offsets from GDB), `dump_image` 768,000 bytes, turn it 90 degrees. The app goes on after `resume`. Source: third slot. Badge: yes. Belongs: unattended.md.
- Look at the size of an uploaded test script on the card before the start: a failed upload costs a run and a `badge_recover`. Source: third slot. Badge: yes. Belongs: unattended.md.
- Files read on the other core while the game starts make the start longer, as there is one card: 2 MB more cost 3 s. Source: third slot. Badge: yes. Belongs: storage-memory.md.

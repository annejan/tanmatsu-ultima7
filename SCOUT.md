# Scout: Ultima VII (The Black Gate, Serpent Isle) with Exult on the Tanmatsu

**Verdict: go, with small cuts, on Exult 1.12.1, as one ordinary app (no plugin).**
A 32-bit PC build holds 6.3 MB of heap at the start in Trinsic and 13.5 to 14.7 MB while walking through Britain
by day (measured). The engine is 1.71 MB as RV32 code without its picture scalers (measured), about 2.6 MB with
ESP-IDF (estimated; the limit is 3.2 MB). A full redraw at 400x240 is 0.9 million host instructions, about 4 ms
(estimated).

The cuts: two small changes that stop the heap from growing on a tour of the whole world, no scalers, no file
checksums at the start, and a block cache under the file reads. The last one is work, not a detail: the slow card
is the largest risk, not memory or speed.

Scouted 2026-12-26 on a PC only. Nothing ran on the badge and there is no port code. Engine: `exult/exult`,
tag `v1.12.1` (`cacb4f584`, 2026-01-08), GPL-2.0-or-later. Data: the owner's GOG copies of The Black Gate (with
The Forge of Virtue) and Serpent Isle, unpacked with innoextract, never run, never committed.

**measured** = I ran it on the PC and give the output. **read** = I read it in the code. **estimated** = my
estimate. Every badge time below is an estimate at **4.0 ms for a million host instructions**. That rate was
measured on the badge for tanmatsu-picodrive, a C emulator core whose RAM is internal. Exult follows pointers
through PSRAM, so it can be slower, and I do not know by how much.

## Which version

| Version | Date | Library | Code as RV32 `-Os` (measured) | Remarks |
|---|---|---|---|---|
| 1.6 | 2020-04 | SDL 1.2 or 2 | 1.67 MB, scalers included | 3 of 197 files failed; two are tools, one (`Gump_model.cc`) was not looked at. Not run |
| **1.12.1** | 2026-01 | SDL 2 | **1.71 MB without scalers, 2.26 MB with** | all files compiled, run and measured |
| master | 2026-12 | SDL 3 | not measured | Rewrites the picture path: 188 SDL functions against 92, layers, GPU shaders (read) |

1.12.1 is not too heavy, so an older release gains nothing. Of its code, `.data` is 13 KB and `.bss` 11 KB:
nothing static that hurts the internal RAM. The size is C++17 with exceptions and RTTI in it, zlib, SDL and
ogg/vorbis not in it.

## Memory (measured)

Heap of the engine's own code only, in a `-m32` build; SDL and X11 are not counted. Music and sound were on.
"Uncut" is 1.12.1 as it is; "cut" has `scout/patches/memory-cuts.patch` (80 lines of diff).

| Case | Screen | Uncut | Cut |
|---|---|---|---|
| The Black Gate, new game, Trinsic | 320x200 | 6.3 MB | 6.1 MB (400x240) |
| After 15 s of walking out of Trinsic | 320x200 | 11.3 MB | |
| Peak while saving and loading there | 320x200 | 11.4 MB | |
| Britain by day, 48 s on foot and at a run | 320x200 | 13.5 to 14.6 MB | |
| the same | 400x240 | | 12.3 to 13.5 MB |
| the same | 800x480 | | 13.0 to 15.6 MB |
| Peak while saving and loading in Britain | 320x200 | 14.7 MB | 13.6 MB (400x240) |
| After that load | 320x200 | 8.0 MB | 7.8 MB (400x240) |
| Serpent Isle, start and a walk | 320x200 | | 5.9 to 6.1 MB |
| Tour of 81 places over the whole map, no restart: peak | 320x200 | **27.5 MB** | **21.3 MB** |
| the same tour | 800x480 | 35.2 MB | 27.3 MB |
| the same tour, Serpent Isle | 400x240 | | 22.0 MB |

- The badge has about 21 to 25 MB for the engine (from the task; tanmatsu-openttd has 28.3 MB free before its
  engine starts). Normal play fits uncut. The tour is far worse than a real session, and a load of a saved game gives
  the memory back. Uncut, though, a very long session could run out.
- **The engine already swaps the world.** It keeps the 9 superchunks (of 144) around the player and packs the
  others (`Game_map::cache_out`, `gamemap.cc`). What still grows on a tour:

| Largest blocks after the uncut tour (22.3 MB of it listed) | Bytes | Can it shrink |
|---|---|---|
| Terrain tables, 4.1 KB for each of up to 3,072 | 6,545,088 | **Done in the patch**: 4 bytes a tile in place of 16, and a table that no chunk uses is freed. Left: 0.28 MB |
| Scenery objects of the superchunks in memory | 2,781,820 | no; bounded by the 9 to 16 superchunks |
| `Map_chunk` shells | 2,453,168 | 4.3 MB for the whole map; could be freed too (not tried) |
| Shape pictures, never freed | 2,428,532 | bounded by `SHAPES.VGA`: 7.3 MB (Black Gate), 8.8 MB (Serpent Isle). A limit is easy to add (not tried) |
| Links between objects for the drawing order | 1,697,868 | no |
| 100 drawn ground pictures of 16 KB | 1,640,400 | yes, the limit is a constant (`Figure_queue_size`, `chunkter.cc`) |

- There are 120,000 to 200,000 small blocks. Put them in PSRAM; `SPIRAM_MALLOC_ALWAYSINTERNAL` must stay low.

## CPU (measured in host instructions, badge time estimated)

| Work | 320x200 | 400x240 | 800x480 |
|---|---|---|---|
| Full redraw, Trinsic | 1.29 M: 5 ms | | |
| Full redraw, Britain, 8 places | | | 2.3 to 6.0 M: 9 to 24 ms |
| Full redraw, Britain road | 0.61 M: 2.4 ms | 0.94 M: 3.8 ms | 5.2 M: 21 ms |
| Usual frame while walking, mean (largest) | 0.15 to 0.23 M (1.2 M) | 0.10 to 0.24 M (1.7 M) | 0.31 to 1.23 M (5.7 M) |
| Game logic, a second of play in Britain | 1 to 27 M: up to 0.11 s | 1 to 43 M: up to 0.17 s | 9 to 169 M: up to 0.67 s |
| Music (OPL) and mixing, a second, 22,050 Hz stereo | 16 to 25 M: 0.06 to 0.10 s | same | same |
| Smooth scrolling on, about 92 pictures a second | | 0.9 to 1.2 M a picture | |

- At 320x200 or 400x240 the game takes under a third of one core, sound included. 800x480 is not a safe
  default.
- "Usual frame" leaves out Exult's own way to the screen (3.2 M a frame at 320x200: 8 to 32 bits, then SDL).
  The port replaces it with the PPA colour table path.
- **Stalls.** When the player crosses into new superchunks, one tick costs 60 to 110 M instructions at 320x200 and
  400x240: about 0.25 to 0.45 s, plus the card. At 800x480 one tick took 380 M: 1.5 s. Part of it is a slow look-up of shapes
  (`Shape_manager::cache_shape`, a third of the samples in a profile of 81 teleports), which is easy to
  replace. The original game also paused here, as far as I remember (not checked).
- Start: 3,100 to 3,600 M instructions, about 13 s, half of it file checksums byte by byte. A save is 210 to
  540 M (1 to 2 s), a load 480 to 550 M (2 s), with the fades switched off
  (`config/video/disable_fades`). With them a load was 5,100 to 5,700 M, because the fade draws as fast as it can.

## The card: the largest risk (measured with strace, 400x240)

| Run | Read calls ask for | With a 1 MB cache of 4 KB blocks (simulated) |
|---|---|---|
| Start only | 164 MB | 47 MB in 605 runs |
| Start, a teleport and 8 s of running | 189 MB | 52 MB in 981 runs |
| The same with a save and a load | 227 MB | 54 MB in 1,283 runs |

- Each seek throws the 8 KB buffer away and fills it again for a few bytes: 74 MB of `SHAPES.VGA` and 26 MB of
  `npc.dat` (0.05 MB of data) at a start. At 2.8 MB/s through stdio (`storage-memory.md`) the start would
  take a minute.
- With the cache, 47 MB is still 17 s. At least 20 MB of it are whole-file reads that a port can drop: checksums of
  Exult's own files, and the look at Serpent Isle while The Black Gate starts. My estimate for a finished
  port: 10 to 15 s to start.
- All reads go through one place (`U7open_in`, `files/utils.cc`, and `files/databuf.h`), so the cache is one
  file of port code.
- I counted up to 34 game files at once in the strace log. The BSP's plain mount allows 10: use
  `bsp_storage_mount_advanced`.

## Sound

- **Music needs no MT-32.** Exult has its own OPL synthesizer (`fmopl.cpp`) and reads the game's AdLib
  instruments (`XMIDI.AD`, `ADLIBMUS.DAT`), so it plays the original AdLib score (read). It ran and gave a
  signal (measured: RMS 1,400 of 32,768); nobody listened. MT-32 emulation, FluidSynth and Timidity stay out. OGG
  music is possible with a pack that the player adds.
- **Speech** is in both games' data (1.5 and 1.8 MB) and is a plain sample player (read; not heard).
- **Sound effects are missing** without one of Exult's own effect packs (the log says "file not found, and
  fallbacks are missing"). The packs are a separate download; I did not look at their licence. The MIDI effects option is off
  by default, and upstream itself says "sounds horrible".
- The MIDI driver runs on `std::thread` with a condition variable. OPL and the mixer fit on the second core.

## Picture

- **Take 400x240, doubled to fill the panel.** I looked at the pictures: the world fills it, the inventory
  windows (made for 320x200) fit, and it costs as much memory as 320x200. 320x200 with bars is the original view
  and can be a setting. 800x480 shows four times the world with tiny figures, and stalls longer.
- The engine draws in 8 bits with a palette, in one buffer, and knows its dirty rectangle: what `tpk_display`
  wants.

## Keys and mouse

- The game needs a pointer: walk (hold the right button), look (click), use (double click), move things (drag). The
  arrow keys walk too (read, `defaultkeys.txt`).
- Everything else has a letter: I inventory, C combat, S save and load, T target mode (then the arrows pick a target), F feed, K keys, M map,
  B spell book, Z statistics. Answers in a conversation can be picked with 1, 2, 3 (read, `ucinternal.cc`).
- So: arrows walk, a modifier with the arrows moves the pointer, two keys are the buttons, a USB mouse as well. That
  is tanmatsu-homm2's scheme. F10 is only the cheat to see the end; F2 and F3 are cheats too and exist on the badge.

## Saves

The engine saves and loads itself (measured, both games). A save is one zip of about 190 KB (Black Gate) or 215 KB
(Serpent Isle). While playing, the state is 158 small files (0.4 MB) in a `gamedat` folder on the card, written
again at each save: many small writes on FAT, not measured.

## Licence

- Exult is GPL-2.0-or-later; the few files without that header are small libraries (CRC, SHA-1, minizip, `span.h`)
  and two unused ones, whose licences are to be listed at the start of a port. The port kit (MIT, BSD) and
  tanmatsu-homm2's SDL 2 layer (MIT) can go in, and so can ESP-IDF (Apache-2.0, by way of GPL-3).
- The games are sold on GOG. Players bring their own `STATIC` folders; `exult.flx`, `exult_bg.flx` and
  `exult_si.flx` are given out by Exult. (Later: they also have parts of the games in them and do not come with the app; see NOTES.md.)

## Nearest sibling

**tanmatsu-homm2** (fheroes2): C++17, SDL 2, 8-bit picture, GPL-2.0-or-later, a keyboard-driven pointer, one app
of 2.78 MB, published. Take its scaffold, `sdl2_*.c`, events file and `opendir` wrap. For OPL on the second
core: tanmatsu-picodrive's or tanmatsu-openttd's music notes. No Ultima VII engine exists in ScummVM's tree.

## The plan

1. Repository from tanmatsu-homm2's scaffold and the port kit; Exult 1.12.1 as an unchanged submodule, patched
   from outside. PC build with the badge's options as the reference.
2. Picture: replace `imagewin.cc`'s surfaces with one 8-bit 400x240 buffer to `tpk_display`; scalers, screenshot and PNG out.
3. Files: the block cache under `U7open_in`, checksums off, one game chosen before anything is scanned. **Before
   the first badge run**, so that the first start does not take a minute.
4. First badge build: Trinsic, no sound. Measure at once: ms a tick, ms a redraw, the stall at a superchunk
   border, free PSRAM, start time. These replace the 4.0 ms rate.
5. Memory cuts from `scout/patches/`, a limit on shape pictures; then a teleport tour on the badge.
6. Sound on core 1: OPL, speech, then the effects question. Pointer, keys, USB mouse.
7. Serpent Isle, saves, a human plays an hour in each game.

The data for the card is staged in a folder outside the repository (411 files, 53.7 MB, with a manifest).

## Risks, largest first

1. **The card**: start time and the pause at each superchunk border. Many small reads; the cache is simulated, not written.
2. **The rate**: pointer-heavy C++ in PSRAM can be slower than 4.0 ms a million. At twice that, 400x240 still
   takes about 60 % of one core; the stalls become a second.
3. **Very long sessions**: with the cuts 21 to 22 MB at the end of a world tour, near the limit. A shape limit and
   freeing `Map_chunk` shells would give several MB more; neither was tried.
4. The app size: 2.6 MB is an estimate from two parts. 0.34 MB of the engine is exception tables.
5. No sound effects without a pack.

## Not verified

- Anything on the badge. A played game: no conversation was opened (my clicks missed), no fight, no spell, no dungeon, no
  boat ride by hand, no intro or ending film. A party of eight was not measured; the tests had one follower or two.
- The cut build past the tours, saves and walks above. Whether an object is lost by the cuts was not compared.
- Sound by ear; speech; the size and licence of the effect packs; memory with OGG effects loaded.
- Britain in the numbers is the road by the castle and the fields; the Serpent Isle towns were not found by my
  guessed coordinates (forest, swamp and ice instead), only the tour passes near them.
- Fragmentation of the badge's heap with 200,000 small blocks.

## Files

- `scout/build.sh`, `apply-hook.py`, `link-hook.sh`, `hook/`: the measuring build of 1.12.1.
- `scout/run.sh`, `scout/scripts/`: headless scripted runs. `scout/sites.py`: heap and profile by function.
- `scout/iocache.py`: replays a strace log through a block cache.
- `scout/rv32-objects.py`: RV32 objects and the trial link.
- `scout/patches/memory-cuts.patch`: the two memory cuts.
- Not committed: `upstream*/`, `data/`, `host/`.

```
scout/build.sh upstream-v1.12.1 32
scout/apply-hook.py host/b32-upstream-v1.12.1      # then, for the cuts: patch -p1 in that folder
scout/link-hook.sh
NEW=1 scout/run.sh bg talk scout/scripts/talk.txt 400 240   # a new game
scout/run.sh bg britain scout/scripts/britain.txt 400 240
```

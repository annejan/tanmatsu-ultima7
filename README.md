# Ultima VII for Tanmatsu

[Exult](https://exult.info) 1.12.1, the free engine for Ultima VII: The Black
Gate and Ultima VII Part Two: Serpent Isle, on the
[Tanmatsu](https://tanmatsu.cloud) badge (ESP32-P4, 800x480, no GPU).

You need your own copy of one of the games. The app and this repository
contain no game data.

**Status: first version, not yet played by hand on the badge.** Scripts have
played both games on it: the start, walks through towns, a conversation, saves
and loads. See "Not tried yet" below.

## What you get

- Both games on the whole 800x480 screen, with music and speech. No sound
  effects yet.
- The built-in keyboard alone is enough; a USB mouse works too.
- A start takes 15 to 30 seconds, a save one or two, a load up to four.

## Install

1. Install the app from the app repository on the badge, or the
   `ultima7-tanmatsu.bin` of a release over badgelink.
2. Make a folder `ultima7` on the SD card.
3. Copy the folder `STATIC` of your game into it. The GOG edition works; on
   Linux and macOS `innoextract` opens its installer.
4. Copy three files of Exult 1.12.1 into `ultima7/data`.

| On the card | What | Size |
|---|---|---|
| `/ultima7/blackgate/STATIC/` | The Black Gate: its folder `STATIC` | 18 MB |
| `/ultima7/serpentisle/STATIC/` | Serpent Isle: its folder `STATIC` | 22 MB |
| `/ultima7/data/` | `exult.flx`, `exult_bg.flx`, `exult_si.flx`, all three | 13 MB |

One of the two games is enough. If something is missing, the app says what.

### Where to get Exult's three files

Exult's Android package has them, and it is a zip file. Download
`exult-1.12.1.apk` from
[Exult's files on SourceForge](https://sourceforge.net/projects/exult/files/exult-all-versions/1.12.1/)
(59 MB), open it with any zip program (rename it to `.zip` if you must), and
copy the three files from `assets/data`. Take version 1.12.1: the app is made
for those files.

Or make the same files from the source in this repository, with `g++`:
`tools/make_flx.sh`.

They are not in the app, because not all in them is Exult's own work: they also
have pictures and music from the two games.

## Saved games

Press `s` in the game to save or load. **A new game is on the card only after
your first save.** The app writes a new file before it replaces an old one, so
a power cut leaves you the older or the newer game, whole.

If the game stops with an error, it first saves what you played as "Crash
Save", and the error screen says how to go on with it.

Saved games (`exult*.sav`) are in the folder of the game, next to `STATIC`.
Settings are in `/ultima7/exult.cfg`. An update of the app touches neither.

## Keys

| Key | Does |
|---|---|
| Arrows | move the pointer (faster while held) |
| Left space bar | left mouse button: twice on a person to talk, on a thing to use it; hold to drag |
| Right space bar | right mouse button: hold it to walk to the pointer |
| Middle space bar | Space |
| Fn + arrows | arrow keys (walk) |
| Fn + F | pictures per second |
| Esc | the menu; also skips the intro film |
| Volume keys | louder and quieter |
| Power button | leave the game (twice: at once) |

A USB mouse on the USB-A port works too. The other keys are Exult's own: `i`
inventory, `c` combat, `s` save and load.

## Good to know

- The first menu asks which game you want. The red cross next to a name says
  that there are no sound effects; the game works.
- The intro film comes first; `Esc` skips it. The Black Gate and Serpent Isle
  then begin with a scene in which you cannot walk. That is the game, not a
  hang.
- A jump to a far place (a moongate, a load) takes up to three seconds.

## Not tried yet

Nobody has done these by hand on the badge:

- playing at all: the keys, the pointer, a USB mouse, typing a name;
- hearing how music and speech sound (a microphone heard music);
- a fight with a real enemy, spells, dungeons, a full party, the end of either
  game;
- playing for hours: the longest run was under four minutes.

## What is different from Exult on a PC

- The picture is 400x240, doubled to fill the panel. The original's 320x200
  shows less of the world; `exult.cfg` can have it back. There are no scalers.
- Music (Exult's own OPL synthesizer) and speech. Sound effects are off.
- The next part of the map is read a bit at a time while you walk. The ground
  and the pictures of all things are kept in memory as long as there is room.
- People give up sooner when there is no way to where they want to go.
- Files go through a cache, because the card is slow for small reads, and the
  checksums of Exult's own data files are not calculated at each start.
- No Exult Studio, no Ogg Vorbis music, no screenshots as PNG.

## Build

```
git clone --recursive <this repository>
make build DEVICE=tanmatsu
make install DEVICE=tanmatsu   # over badgelink, with the launcher running
```

ESP-IDF v6.0.2. `RELEASE=1` builds without log and console; `RELEASE=1
SCRIPT=1` is that build with the test scripts in it, for measuring. The engine is an
unchanged submodule; `tools/prepare_engine.py` makes the copy that is built,
with `components/exult/patches/` applied.

## Tests on the PC

`tools/host/build.py` builds the same tree for the PC, 32-bit, and
`tools/host/run.py tools/host/tests/*.txt` plays scripts in it without a
display. They need the game data in `data/bg` and `data/si`. A debug build on
the badge plays the same scripts from `/sd/ultima7/test/script.txt`.

## Licence

GPL-2.0-or-later, like Exult. `LICENSE` lists the parts.

Ultima is a trademark of Electronic Arts. This port is not made, endorsed or
supported by Electronic Arts or by the Exult Team.

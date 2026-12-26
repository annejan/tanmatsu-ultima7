# Ultima VII for Tanmatsu

[Exult](https://exult.info) 1.12.1, the free engine for Ultima VII: The Black
Gate and Ultima VII Part Two: Serpent Isle, on the
[Tanmatsu](https://tanmatsu.cloud) badge (ESP32-P4, 800x480, no GPU).

**Status:** in development. The Black Gate runs on the badge in a scripted
test; nobody has played it there yet. A new game takes about half a minute to
start, a save about 15 seconds and a load about half a minute. `NOTES.md` has
what was built, measured and tested.

You need your own copy of the game. The app and this repository contain no
game data.

## Game data

Make a folder `ultima7` on the SD card and copy into it, from an installed or
extracted copy of the game (the GOG edition works; `innoextract` opens its
installer):

| On the card | From | Size |
|---|---|---|
| `/sd/ultima7/blackgate/STATIC/` | The Black Gate: `STATIC/` | 18 MB |
| `/sd/ultima7/serpentisle/STATIC/` | Serpent Isle: `STATIC/` | 22 MB |
| `/sd/ultima7/data/` | Exult 1.12.1: `exult.flx`, `exult_bg.flx`, `exult_si.flx` | 13 MB |

One of the two games is enough. Without the files the app says which one it
misses and goes back to the launcher. Saves, settings (`exult.cfg`) and, in a
debug build, the log (`ultima7-log.txt`) go into the same folder.

## Keys

| Key | Does |
|---|---|
| Arrows | move the pointer (faster while held) |
| Left space bar | left mouse button: twice on a person to talk, on a thing to use it; hold to drag |
| Right space bar | right mouse button: hold it to walk to the pointer |
| Middle space bar | Space |
| Fn + arrows | arrow keys (walk) |
| Fn + F | pictures per second |
| Power button | leave the game (twice: at once) |

A USB mouse on the USB-A port works too. The other keys are Exult's own: `i`
inventory, `c` combat, `s` save, `Esc` the menu.

## What is different from Exult on a PC

- The picture is 400x240, doubled to fill the panel. The original's 320x200
  shows less of the world; `exult.cfg` can have it back. There are no scalers.
- Music (Exult's own OPL synthesizer) and speech. Sound effects are off.
- The next part of the map is read a bit at a time while you walk.
- Files go through a cache, because the card is slow for small reads, and the
  checksums of Exult's own data files are not calculated at each start.
- No Exult Studio, no Ogg Vorbis music, no screenshots as PNG.

## Build

```
git clone --recursive <this repository>
make build DEVICE=tanmatsu
make install DEVICE=tanmatsu   # over badgelink, with the launcher running
```

ESP-IDF v6.0.2. `RELEASE=1` builds without log and console. The engine is an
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

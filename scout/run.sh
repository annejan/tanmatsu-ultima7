#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Scout tool: run the measuring build headless with a script.
# Usage: scout/run.sh <bg|si> <run name> <script> [width height] [command in front, e.g. valgrind ...]
# Environment: NEW=1 starts from no saved game; MUSIC=yes|no; SCOUT_SITES=1 records call sites; EXE.
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
game=$1 name=$2 script=$(realpath "$3"); w=${4:-320} h=${5:-200}; shift 3; [ $# -lt 2 ] || shift 2
B=${EXE:-$ROOT/host/b32-upstream-v1.12.1/exult}
R=$ROOT/host/run/$name; mkdir -p "$R"
export HOME=$ROOT/host/home-$game${HOMETAG:-}
[ -z "${NEW:-}" ] || rm -rf "$HOME"
mkdir -p "$HOME/.exult"
cat > "$R/exult.cfg" <<XML
<config>
 <disk>
  <data_path>$ROOT/host/b32-upstream-v1.12.1/data</data_path>
  <game>
   <blackgate><path>$ROOT/data/bg</path></blackgate>
   <serpentisle><path>$ROOT/data/si</path></serpentisle>
  </game>
  <save_compression_level>${ZIP:-1}</save_compression_level>
 </disk>
 <video>
  <display><width>$w</width><height>$h</height></display>
  <game><width>$w</width><height>$h</height></game>
  <scale>1</scale><scale_method>point</scale_method><fill_mode>Fill</fill_mode><fill_scaler>point</fill_scaler>
  <share_video_settings>yes</share_video_settings><fullscreen>no</fullscreen><disable_fades>${NOFADE:-yes}</disable_fades>
 </video>
 <audio>
  <enabled>yes</enabled><sample_rate>${RATE:-22050}</sample_rate><stereo>${STEREO:-yes}</stereo>
  <midi><enabled>${MUSIC:-yes}</enabled><driver>FMOpl</driver><use_oggs>no</use_oggs></midi>
  <effects><enabled>yes</enabled></effects><speech><enabled>yes</enabled></speech>
 </audio>
 <gameplay><smooth_scrolling>${SMOOTH:-0}</smooth_scrolling><skip_splash>yes</skip_splash><skip_intro>yes</skip_intro></gameplay>
</config>
XML
export SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=${AUDIODRV:-dummy} SDL_RENDER_DRIVER=software
export SCOUT_SCRIPT=$script SCOUT_OUT=$R
cd "$R"
timeout ${LIMIT:-600} taskset -c 11 "$@" "$B" --$game --nomenu --nocrc -c "$R/exult.cfg" > "$R/log.txt" 2>&1 || echo "exit $?"
grep -aE "^(MARK|  (tick|paint|show|full|audio)|SAVE|LOAD|STARTUP|unknown)|rror|xception" "$R/log.txt" || true

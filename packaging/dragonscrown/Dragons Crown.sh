#!/bin/bash

XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}

if [ -d "/opt/system/Tools/PortMaster/" ]; then
  controlfolder="/opt/system/Tools/PortMaster"
elif [ -d "/opt/tools/PortMaster/" ]; then
  controlfolder="/opt/tools/PortMaster"
elif [ -d "$XDG_DATA_HOME/PortMaster/" ]; then
  controlfolder="$XDG_DATA_HOME/PortMaster"
else
  controlfolder="/roms/ports/PortMaster"
fi

source $controlfolder/control.txt

export PORT_32BIT="Y"

[ -f "${controlfolder}/mod_${CFW_NAME}.txt" ] && source "${controlfolder}/mod_${CFW_NAME}.txt"

get_controls

GAMEDIR=/$directory/ports/dragonscrown

> "$GAMEDIR/log.txt" && exec > >(tee "$GAMEDIR/log.txt") 2>&1

cd "$GAMEDIR"

# log.txt is the file to attach to a bug report: this header, everything
# dcrt prints (build, system, GPU, errors) and its fps/RAM summary at exit.
echo "=== Dragon's Crown port log, $(date '+%Y-%m-%d %H:%M:%S') ==="
echo "device: ${DEVICE_NAME:-?} ($(tr -d '\0' < /proc/device-tree/model 2>/dev/null)), CFW: ${CFW_NAME:-?} ${CFW_VERSION:-}"
echo "screen: ${DISPLAY_WIDTH:-?}x${DISPLAY_HEIGHT:-?}, settings: $(grep -v '^#' "$GAMEDIR/settings.txt" 2>/dev/null | tr '\n' ' ')"
free -m 2>/dev/null | sed -n '1,3p'
# dcrt is 32-bit: list the 32-bit GPU libraries and GPU devices it can use.
echo "gpu: $(ls /dev/mali* /dev/dri/card* /dev/fb0 2>/dev/null | tr '\n' ' ')"
echo "gl32: $(ls /usr/lib32/libEGL.so* /usr/lib32/libGLESv2.so* /usr/lib32/libmali.so* /usr/lib/arm-linux-gnueabihf/libEGL.so* /usr/lib/arm-linux-gnueabihf/libGLESv2.so* /usr/lib/arm-linux-gnueabihf/libmali* 2>/dev/null | tr '\n' ' ')"

# dcrt needs glibc 2.38. Run it once with no arguments (it only prints its
# usage line): if the system's glibc is too old, the loader refuses it and
# the port runs dcrt-glibc2.28, the same runtime built against glibc 2.28.
$ESUDO chmod +x "$GAMEDIR/dcrt" "$GAMEDIR/dcrt-glibc2.28" 2>/dev/null
BINARY=dcrt
probe=$("$GAMEDIR/dcrt" 2>&1)
if ! printf '%s\n' "$probe" | grep -q '^usage:' && [ -x "$GAMEDIR/dcrt-glibc2.28" ]; then
  echo "dcrt can't start here: $(printf '%s\n' "$probe" | grep -m1 -i 'glibc\|not found\|error')"
  BINARY=dcrt-glibc2.28
fi
echo "binary: $BINARY"

export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
export DCRT_APP0="$GAMEDIR/gamedata"
export DCRT_SAVE="$GAMEDIR/save"
# One mapped vertex buffer ring: faster on Mali, and fences keep it safe.
export DCRT_RING=unsync
# On 64-bit firmware with a 32-bit set in /usr/lib32 (Knulli), SDL finds the
# 64-bit libEGL first and fails ("wrong ELF class"). Point it at the 32-bit one.
if [ -z "$SDL_VIDEO_EGL_DRIVER" ] && [ -e /usr/lib32/libEGL.so.1 ]; then
  export SDL_VIDEO_EGL_DRIVER=/usr/lib32/libEGL.so.1
  [ -e /usr/lib32/libGLESv2.so.2 ] && export SDL_VIDEO_GL_DRIVER=/usr/lib32/libGLESv2.so.2
fi
mkdir -p "$DCRT_SAVE"
# Settings live in settings.txt next to this port. performance=1 (the
# default) renders at a lower resolution for more speed; performance=0 is
# sharper but slower.
[ -f "$GAMEDIR/settings.txt" ] || printf '# performance=1: lower render resolution, faster (default)\n# performance=0: sharper, slower\nperformance=1\n' > "$GAMEDIR/settings.txt"
if grep -q '^performance=0' "$GAMEDIR/settings.txt"; then
  export DCRT_PERFORMANCE=0
fi
# egl_check=1 tests the GPU libraries before SDL opens the window, for
# reports where the game crashes or shows no picture.
grep -q '^egl_check=1' "$GAMEDIR/settings.txt" && export DCRT_EGL_CHECK=1
# language=korean (or chinese, japanese, english) sets the system language
# the game sees. Only releases that hold that language change: the Asian
# release (PCSH00050) has Traditional Chinese (the default) and Korean text.
lang=$(sed -n 's/^language=\([A-Za-z0-9-]*\).*/\1/p' "$GAMEDIR/settings.txt" | tail -n 1)
[ -n "$lang" ] && export DCRT_LANG="$lang"
# trace_input=1 in settings.txt logs every button press, for mapping bugs.
grep -q '^trace_input=1' "$GAMEDIR/settings.txt" && export DCRT_TRACE_INPUT=1
# audio_buffer=N sets the sound device buffer in frames (default 1024;
# try 2048 or 4096 if the sound crackles). audio_dump=1 records the game's
# sound to audio.wav (first 5 minutes) for bug reports.
ab=$(sed -n 's/^audio_buffer=\([0-9][0-9]*\).*/\1/p' "$GAMEDIR/settings.txt" | tail -n 1)
[ -n "$ab" ] && export DCRT_AUDIO_SAMPLES="$ab"
grep -q '^audio_dump=1' "$GAMEDIR/settings.txt" && export DCRT_AUDIO_DUMP="$GAMEDIR/audio.wav"
# Text needs a TrueType font. dcrt knows the usual system paths; on systems
# without them (EmuELEC) take the first sans font found here.
if [ -z "$DCRT_FONT" ] && [ ! -f font.ttf ] && [ ! -f font.otf ]; then
  for f in /usr/share/fonts/truetype/dejavu/DejaVuSans.ttf /usr/share/fonts/liberation/LiberationSans-Regular.ttf; do
    [ -f "$f" ] && break
    f=
  done
  if [ -z "$f" ]; then
    f=$(find /usr/share/fonts /usr/share/kodi/media/Fonts /usr/share/emulationstation /usr/config/emulationstation "$controlfolder" -maxdepth 5 -iname '*sans*.ttf' 2>/dev/null | grep -iv 'bold\|italic\|oblique\|mono\|cjk' | head -n 1)
    [ -n "$f" ] && export DCRT_FONT="$f"
  fi
  echo "font: ${f:-none found}"
fi

if [ ! -f gamedata/eboot.bin ]; then
  pm_show_error "Copy your own decrypted Dragon's Crown (PCSE00019 or PCSH00050) files into ports/dragonscrown/gamedata, so that gamedata/eboot.bin exists, then launch the game again." --title "Game files missing" --type warning
  exit 1
fi

$GPTOKEYB "$BINARY" &
pm_platform_helper "$GAMEDIR/$BINARY"

./$BINARY --run gamedata/eboot.bin
echo "=== $BINARY exited with code $? ==="

pm_finish

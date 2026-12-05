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

# Log header for bug reports; dcrt adds its build, system, GPU and settings.
echo "=== Dragon's Crown port log, $(date '+%Y-%m-%d %H:%M:%S') ==="
echo "device: ${DEVICE_NAME:-?}, CFW: ${CFW_NAME:-?} ${CFW_VERSION:-}, screen: ${DISPLAY_WIDTH:-?}x${DISPLAY_HEIGHT:-?}"

$ESUDO chmod +x "$GAMEDIR/dcrt" "$GAMEDIR/dcrt-glibc2.28" "$GAMEDIR/dcgl/dcgl-server"   "$GAMEDIR/lib32/ld-linux-armhf.so.3" 2>/dev/null
BINARY=dcrt
RUN=()
if [ ! -e /lib/ld-linux-armhf.so.3 ] && [ -x "$GAMEDIR/lib32/ld-linux-armhf.so.3" ]; then
  # No 32-bit system at all (Knulli on PowerVR devices such as the A133P):
  # start dcrt through the loader and libraries in lib32, and let dcgl pass
  # graphics, input and sound to the 64-bit side.
  RUN=("$GAMEDIR/lib32/ld-linux-armhf.so.3" --library-path "$GAMEDIR/dcgl:$GAMEDIR/lib32")
  export DCRT_GL_FORWARDER=1 DCGL_REMOTE_SDL=1
  echo "graphics: dcgl (64-bit GL helper), 32-bit libraries from lib32"
elif ! "$GAMEDIR/dcrt" 2>&1 | grep -q '^usage:' && [ -x "$GAMEDIR/dcrt-glibc2.28" ]; then
  # Use the glibc 2.28 build when the system glibc is older than 2.38 (dcrt only prints its usage line).
  BINARY=dcrt-glibc2.28
fi
echo "binary: $BINARY"

export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
export DCRT_APP0="$GAMEDIR/gamedata"
export DCRT_SAVE="$GAMEDIR/save"
# One mapped vertex buffer ring: faster on Mali.
export DCRT_RING=unsync
mkdir -p "$DCRT_SAVE"

# muOS on PowerVR devices (A133P) has no 32-bit GPU driver, and its 32-bit
# GL forwarder (mugl) offers only OpenGL ES 2.0. Draw through dcgl instead:
# a 64-bit helper that runs dcrt's OpenGL ES 3.1 calls on the 64-bit driver.
# DCRT_DCGL=1 forces it, DCRT_DCGL=0 turns it off.
if [ ${#RUN[@]} = 0 ] && [ -x "$GAMEDIR/dcgl/dcgl-server" ] && [ "${DCRT_DCGL:-auto}" != 0 ] &&
   { [ "${DCRT_DCGL:-auto}" = 1 ] || grep -q mugl /usr/lib32/libGLESv2.so.2 2>/dev/null; }; then
  export LD_LIBRARY_PATH="$GAMEDIR/dcgl${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" DCRT_GL_FORWARDER=1
  echo "graphics: dcgl (64-bit GL helper)"
fi

if [ ! -f gamedata/eboot.bin ]; then
  pm_show_error "Copy your own decrypted Dragon's Crown (PCSE00019 or PCSH00050) files into ports/dragonscrown/gamedata, so that gamedata/eboot.bin exists, then launch the game again." --title "Game files missing" --type warning
  exit 1
fi

$GPTOKEYB "$BINARY" &
pm_platform_helper "$GAMEDIR/$BINARY"

prepare_cache=0
cache="$GAMEDIR/texturecache"
capture="$cache/capture"
encoder="$GAMEDIR/dcrt-etc2-build"
if [ "${DCRT_ETC2_AUTO:-1}" != 0 ] && [ -f "$encoder" ] &&
   [ -z "${DCRT_ETC2_CACHE:-}" ] && [ -z "${DCRT_ETC2_CAPTURE:-}" ]; then
  $ESUDO chmod +x "$encoder" 2>/dev/null
  if [ -x "$encoder" ]; then
    # Before the first launch, build the cache straight from the game's
    # archive (about a minute on an RK3326). dcrt's cache notice reports
    # which textures it halves on this screen, so the encoder stores the
    # same sizes. Textures the game makes at run time are still captured
    # during play and encoded after a clean exit.
    if [ ! -f "$cache/.prebuild-v1" ] && mkdir -p "$cache"; then
      echo "Building texture cache from the game files..."
      if (
        notice="$cache/.notice-out"
        "${RUN[@]}" "./$BINARY" --cache-progress > "$notice" &
        notice_pid=$!
        trap 'kill -KILL "$notice_pid" 2>/dev/null; wait "$notice_pid" 2>/dev/null; rm -f "$notice"' EXIT
        half=""
        for _ in $(seq 100); do
          half=$(sed -n 's/^tex-half //p' "$notice" 2>/dev/null)
          [ -n "$half" ] && break
          kill -0 "$notice_pid" 2>/dev/null || break
          sleep 0.1
        done
        [ -n "$half" ] || exit 1
        prebuild=("${RUN[@]}" "$encoder" --from-game gamedata "$cache" --half "$half")
        if command -v timeout >/dev/null 2>&1; then
          prebuild=(timeout 900 "${prebuild[@]}")
        fi
        "${prebuild[@]}" | grep -v '^progress '
        exit "${PIPESTATUS[0]}"
      ); then
        touch "$cache/.prebuild-v1"
      else
        rm -f -- "$cache/"*.etc2.tmp.??????
        echo "Texture cache build stopped. It continues on the next launch."
      fi
    fi
    if compgen -G "$cache/*.etc2" >/dev/null; then
      export DCRT_ETC2_CACHE="$cache"
    fi
    if [ ! -f "$cache/.initial-build-v1" ] && mkdir -p "$capture"; then
      prepare_cache=1
      if ! compgen -G "$capture/*.rgba" >/dev/null; then
        export DCRT_ETC2_CAPTURE="$capture"
        export DCRT_ETC2_CAPTURE_AUTO=1
      fi
    fi
  fi
fi

"${RUN[@]}" "./$BINARY" --run gamedata/eboot.bin
game_status=$?
echo "=== $BINARY exited with code $game_status ==="

if [ "$prepare_cache" = 1 ] && [ "$game_status" = 0 ]; then
  for texture in "$capture"/*.rgba; do
    [ -f "$texture" ] || break
    echo "Preparing textures for the next launch..."
    encode=("${RUN[@]}" "$encoder" "$capture" "$cache" --consume)
    if command -v timeout >/dev/null 2>&1; then
      encode=(timeout 120 "${encode[@]}")
    fi
    if (
      "${RUN[@]}" "./$BINARY" --cache-progress &
      notice_pid=$!
      trap 'kill -KILL "$notice_pid" 2>/dev/null; wait "$notice_pid" 2>/dev/null' EXIT
      "${encode[@]}"
    ); then
      touch "$cache/.initial-build-v1"
    else
      echo "Texture preparation stopped. Completed entries can still be used."
    fi
    break
  done
fi

pm_finish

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

# Use the glibc 2.28 build when the system glibc is older than 2.38 (dcrt only prints its usage line).
$ESUDO chmod +x "$GAMEDIR/dcrt" "$GAMEDIR/dcrt-glibc2.28" 2>/dev/null
BINARY=dcrt
if ! "$GAMEDIR/dcrt" 2>&1 | grep -q '^usage:' && [ -x "$GAMEDIR/dcrt-glibc2.28" ]; then
  BINARY=dcrt-glibc2.28
fi
echo "binary: $BINARY"

export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
export DCRT_APP0="$GAMEDIR/gamedata"
export DCRT_SAVE="$GAMEDIR/save"
# One mapped vertex buffer ring: faster on Mali.
export DCRT_RING=unsync
mkdir -p "$DCRT_SAVE"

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

./$BINARY --run gamedata/eboot.bin
game_status=$?
echo "=== $BINARY exited with code $game_status ==="

if [ "$prepare_cache" = 1 ] && [ "$game_status" = 0 ]; then
  for texture in "$capture"/*.rgba; do
    [ -f "$texture" ] || break
    echo "Preparing textures for the next launch..."
    encode=("$encoder" "$capture" "$cache" --consume)
    if command -v timeout >/dev/null 2>&1; then
      encode=(timeout 120 "${encode[@]}")
    fi
    if (
      "./$BINARY" --cache-progress &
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

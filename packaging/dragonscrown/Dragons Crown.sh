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
$ESUDO chmod +x "$GAMEDIR/dcrt" "$GAMEDIR/dcrt-glibc2.28" "$GAMEDIR/dcgl/dcgl-server" 2>/dev/null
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

# muOS PowerVR (A133P) has no 32-bit GLES 3 driver: draw through the 64-bit dcgl helper.
if [ -x "$GAMEDIR/dcgl/dcgl-server" ] && grep -q mugl /usr/lib32/libGLESv2.so.2 2>/dev/null; then
  export DCRT_SDL_LIB="$GAMEDIR/dcgl/libdcglshim.so" DCRT_GL_FORWARDER=1
  echo "graphics: dcgl (64-bit GL helper)"
fi

if [ ! -f gamedata/eboot.bin ]; then
  pm_show_error "Copy your own decrypted Dragon's Crown (PCSE00019 or PCSH00050) files into ports/dragonscrown/gamedata, so that gamedata/eboot.bin exists, then launch the game again." --title "Game files missing" --type warning
  exit 1
fi

$GPTOKEYB "$BINARY" &
pm_platform_helper "$GAMEDIR/$BINARY"

cache="$GAMEDIR/texturecache"
capture="$cache/capture"
encoder="$GAMEDIR/dcrt-etc2-build"

# Shows dcrt's cache notice while a command runs, then closes it.
with_notice() {
  "./$BINARY" --cache-progress > "$cache/.notice-out" &
  # Remember the notice so it can be closed.
  local notice_pid=$!
  # Run the command and keep its exit status.
  "$@"; local status=$?
  # Close the notice.
  kill -KILL "$notice_pid" 2>/dev/null; wait "$notice_pid" 2>/dev/null
  rm -f "$cache/.notice-out"
  return $status
}

# Encodes the game's textures to ETC2 at the size dcrt reports for this screen.
prebuild_cache() {
  # dcrt prints "tex-half <size>" once it knows the screen.
  local half=""
  # Wait up to 10 s for it.
  for _ in $(seq 100); do
    # Stop waiting once the size is known or the notice has quit.
    half=$(sed -n 's/^tex-half //p' "$cache/.notice-out" 2>/dev/null); [ -n "$half" ] && break; kill -0 "$notice_pid" 2>/dev/null || break
    sleep 0.1
  done
  # Encode; the progress lines only feed the on-screen notice.
  [ -n "$half" ] || return 1
  # Encoding stops after 15 minutes; it resumes on the next launch.
  timeout 900 "$encoder" --from-game gamedata "$cache" --half "$half" | grep -v '^progress '
  return "${PIPESTATUS[0]}"
}

prepare_cache=0
# Make the shipped encoder executable.
$ESUDO chmod +x "$encoder" 2>/dev/null
if [ -x "$encoder" ]; then
  # First launch: build the texture cache from the game's archive (about a minute).
  if [ ! -f "$cache/.prebuild-v1" ] && mkdir -p "$cache"; then
    echo "Building texture cache from the game files..."
    # Mark the cache built, or drop half-written files so the next launch resumes.
    if with_notice prebuild_cache; then
      touch "$cache/.prebuild-v1"
    else
      # Drop half-written cache files.
      rm -f -- "$cache/"*.etc2.tmp.??????
      echo "Texture cache build stopped. It continues on the next launch."
    fi
  fi
  # Use the cache once it has entries.
  if compgen -G "$cache/*.etc2" >/dev/null; then
    export DCRT_ETC2_CACHE="$cache"
  fi
  # First session: capture textures the game makes while running, encoded after a clean exit.
  if [ ! -f "$cache/.initial-build-v1" ] && mkdir -p "$capture"; then
    prepare_cache=1
    # Capture only when no textures are waiting to be encoded.
    if ! compgen -G "$capture/*.rgba" >/dev/null; then
      export DCRT_ETC2_CAPTURE="$capture" DCRT_ETC2_CAPTURE_AUTO=1
    fi
  fi
fi

./$BINARY --run gamedata/eboot.bin
game_status=$?
echo "=== $BINARY exited with code $game_status ==="

# Encode the captured textures after a clean exit.
if [ "$prepare_cache" = 1 ] && [ "$game_status" = 0 ] && compgen -G "$capture/*.rgba" >/dev/null; then
  echo "Preparing textures for the next launch..."
  # Mark the first-session build done once the captured textures are encoded.
  if with_notice timeout 120 "$encoder" "$capture" "$cache" --consume; then
    touch "$cache/.initial-build-v1"
  else
    echo "Texture preparation stopped. Completed entries can still be used."
  fi
fi

pm_finish

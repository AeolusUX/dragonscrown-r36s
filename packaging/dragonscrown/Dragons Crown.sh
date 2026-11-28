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

$ESUDO chmod +x "$GAMEDIR/dcrt"

export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
export DCRT_APP0="$GAMEDIR/gamedata"
export DCRT_SAVE="$GAMEDIR/save"
# One mapped vertex buffer ring: faster on Mali, and fences keep it safe.
export DCRT_RING=unsync
mkdir -p "$DCRT_SAVE"
# Settings live in settings.txt next to this port. performance=1 (the
# default) renders at a lower resolution for more speed; performance=0 is
# sharper but slower.
[ -f "$GAMEDIR/settings.txt" ] || printf '# performance=1: lower render resolution, faster (default)\n# performance=0: sharper, slower\nperformance=1\n' > "$GAMEDIR/settings.txt"
if grep -q '^performance=0' "$GAMEDIR/settings.txt"; then
  export DCRT_PERFORMANCE=0
fi

$GPTOKEYB "dcrt" &
pm_platform_helper "$GAMEDIR/dcrt"

if [ ! -f gamedata/eboot.bin ]; then
  echo "ERROR: gamedata/eboot.bin not found. Copy your decrypted Dragon's Crown files into $GAMEDIR/gamedata (see README.md)."
else
  ./dcrt --run gamedata/eboot.bin
  echo "=== dcrt exited with code $? ==="
fi

pm_finish

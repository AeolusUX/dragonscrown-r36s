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

./$BINARY --run gamedata/eboot.bin
echo "=== $BINARY exited with code $? ==="

pm_finish

#!/bin/bash
# SEGMENT: a gamepad groovebox (PortMaster launcher, from PortMaster's basic template)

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

source "$controlfolder/control.txt"
[ -f "${controlfolder}/mod_${CFW_NAME}.txt" ] && source "${controlfolder}/mod_${CFW_NAME}.txt"
get_controls

GAMEDIR="/$directory/ports/segment"
cd "$GAMEDIR" || exit 1

> "$GAMEDIR/log.txt" && exec > >(tee "$GAMEDIR/log.txt") 2>&1

# SEGMENT reads the pad through SDL's game controller API (no gptokeyb: it quits itself with SELECT + START twice,
# saving the project). Projects, samples and settings stay in this folder.
export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
mkdir -p "$GAMEDIR/projects" "$GAMEDIR/samples"

$ESUDO chmod +x "$GAMEDIR/segment.${DEVICE_ARCH}"

pm_platform_helper "$GAMEDIR/segment.${DEVICE_ARCH}"
./segment.${DEVICE_ARCH}

pm_finish

#!/bin/bash
# SEGMENT launcher for ArkOS (Ports). Works with or without PortMaster installed.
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
if [ -f "$controlfolder/control.txt" ]; then
  source "$controlfolder/control.txt"
  get_controls
fi
[ -n "$sdl_controllerconfig" ] && export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"

# the game folder: next to this script (roms or roms2)
GAMEDIR="$(cd "$(dirname "$0")" && pwd)/segment"
[ -d "$GAMEDIR" ] || GAMEDIR="/roms/ports/segment"
[ -d "$GAMEDIR" ] || GAMEDIR="/roms2/ports/segment"
cd "$GAMEDIR" || exit 1

# coming from SLOOPBOX: its projects, once
OLD="$(dirname "$GAMEDIR")/sloopbox"
if [ -d "$OLD/projects" ] && [ ! -f "$GAMEDIR/projects/.from_sloopbox" ]; then
  mkdir -p "$GAMEDIR/projects"
  cp -n "$OLD"/projects/*.sbx "$GAMEDIR/projects/" 2>/dev/null
  touch "$GAMEDIR/projects/.from_sloopbox"
fi
mkdir -p "$GAMEDIR/samples"

chmod +x ./segment 2>/dev/null || ${ESUDO:-sudo} chmod +x ./segment
./segment > "$GAMEDIR/log.txt" 2>&1

if type pm_finish >/dev/null 2>&1; then pm_finish; fi
printf "\033c" > /dev/tty0 2>/dev/null

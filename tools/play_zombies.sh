#!/bin/sh
# Start the POSIX build. With a map name it skips the menus and boots straight into that zombies map:
#   tools/play_zombies.sh                  # main menu (Zombies front end)
#   tools/play_zombies.sh zombie_theater   # straight into Kino der Toten
# GAME_DIR: override the staged or sibling Black Ops data folder.
# EXE: the engine binary (default: the ./run.sh linux output).
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd)
EXE=${EXE:-"$ROOT/build/linux-native/bin/BO1Zombies"}
[ -x "$EXE" ] || { echo "engine not built: $EXE (./run.sh linux)" >&2; exit 1; }
staged=$(dirname "$EXE")
if [ -z "${GAME_DIR:-}" ]; then
    if [ -d "$staged/main" ] && [ -d "$staged/zone" ] && [ -r "$staged/localization.txt" ]; then
        GAME_DIR=$staged
    else
        GAME_DIR="$ROOT/../Call of Duty - Black Ops"
    fi
fi
[ -d "$GAME_DIR/zone" ] && [ -d "$GAME_DIR/main" ] || { echo "game data not found: $GAME_DIR (set GAME_DIR)" >&2; exit 1; }
BO1_GAME_DIR=$(cd "$GAME_DIR" && pwd)
export BO1_GAME_DIR
profile_dir=${XDG_DATA_HOME:-"$HOME/.local/share"}/openbo1
mkdir -p "$profile_dir/main" "$profile_dir/players"
if [ "$#" -gt 0 ]; then
    case "$1" in
        +*|-*) ;;
        *) map=$1; shift; set -- +set bo1_zombies_map "$map" "$@" ;;
    esac
fi
exec "$EXE" +set fs_h "$profile_dir" +set logfile 1 +set net_ip 127.0.0.1 \
    +set bo1_zombies 1 "$@"

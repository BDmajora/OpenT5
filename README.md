# BO1 Zombies

Decompiled engine code for Black Ops 1 Zombies, so mods can change the engine itself, not just scripts and maps.

## Linux

Build with Clang, CMake, Python 3, SDL3, Vulkan, EGL, and the glslang/SPIR-V development libraries.

```sh
./run.sh linux
tools/play_zombies.sh
tools/play_zombies.sh zombie_theater
```

The Linux build stages the game archives, fastfiles, videos and `localization.txt`
beside `build/linux-native/bin/BO1Zombies`. Launch the executable directly from a
file manager or use `tools/play_zombies.sh`. Linux profiles default to
`${XDG_DATA_HOME:-$HOME/.local/share}/openbo1`. The game starts windowed until full
screen is chosen in the graphics options, and the script keeps that saved choice.
Set `GAME_DIR` when the source data is outside the sibling
`Call of Duty - Black Ops` directory. Install FFmpeg for cinematic playback
and xWMA sound on Linux. Cinematics can also use a compatible native Bink runtime.

## Custom maps and mods

The main menu (the TV in the interrogation room) offers **Solo Game**, **Online**, **Mods**, **Settings** and **Quit**.
Solo Game opens the map list, which shows the installed Treyarch maps followed by every custom map it finds. Picking a
map opens the lobby: **Start Game**, **Change Map**, **Field of View**, **Mods** and **Settings**.

Custom maps and mods go in a `mods` (or `usermaps`) folder beside the executable, or in the same folders inside the
profile folder (`~/.local/share/openbo1` on Linux):

```
mods/<name>/<map>.ff          a mod with a map (World at War / Black Ops mod tools layout), plus its mod.ff,
mods/<name>/zone/<map>.ff     <map>_patch.ff, en_<map>.ff and .iwd files
usermaps/<map>/<map>.ff       a map on its own (Black Ops PC / Black Ops III layout), or usermaps/<map>/zone/<map>.ff
mods/<name>/                  a mod without a map: listed on the Mods page and loaded with any map you start
```

A map from `mods/<name>` starts with that folder as `fs_game` (its scripts, sounds and `.iwd` files, and its `mod.ff`
loads with the map); the game goes back to the previous `fs_game` when you return to the menu. The menus show the
title and description from `workshop.json` (`"Title"`, `"Description"`), `mod.json`, `description.txt` (first line is
the title) or the first heading of `README.md`. `bo1_custommaps` in the console lists what was found. The menu pages
themselves are text files in `main/ui/` (`zm_maps.menu`, `zm_lobby.menu`, `zm_mods.menu`; regenerate them with
`tools/gen_zm_menus.py`), and a mod can ship its own copies.

Builds stage World at War dependencies into `waw/` beside the executable. CMake checks for
`Call of Duty World at War` or `Call of Duty World At War` inside or beside the project. Set `WAW_DIR` when running
`run.sh` or pass `-DBO1_WAW_DATA_DIR=/path/to/install` to CMake to use another source. The build copies IWD archives
and the fastfiles used by the importer. Keep `waw/` beside the executable when moving the build. Runtime loads
the copies and works after the original World at War installation is removed.

![](images/1.webp)

![](images/2.webp)

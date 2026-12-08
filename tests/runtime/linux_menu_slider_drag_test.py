"""Drag the Zombies field of view slider with the mouse in a headless game and check that it changes cg_fov.

Regression for the 64-bit slider drag crash: Scroll_Slider_ThumbFunc read the captured item as slot 6 of a pointer array
(byte 24 of scrollInfo_s on 32-bit, byte 48 on 64-bit: past the structure, into g_editItem), so holding mouse 1 on any
menu slider dereferenced a null item on the next painted frame (signal 11 at 0xb4).

The run is memory capped (systemd-run scope) and uses a throwaway profile. Needs the staged build (./run.sh linux) and
game data. Exit code 0 on PASS.

  python3 tests/runtime/linux_menu_slider_drag_test.py [--map zombie_theater]
"""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

# ms after the client reaches CA_ACTIVE (bo1_clientCommands): pause menu, graphics options, thumb, press and hold,
# drag right twice, release. Item 142 of options_graphics is the field of view slider (UI_ModFov_PatchMenus);
# the test looks it up by dvar in the menu dump and fails if the index moved.
STEPS = [
    (19000, "bo1_uimouse key 27"),
    (20000, "openmenu options_graphics"),
    (21000, "bo1_uimouse moveslider options_graphics {item}"),
    (21500, "bo1_itemkey options_graphics {item} 200 hold"),
    (22000, "bo1_uimouse move 430 419"),
    (23000, "bo1_mod_fov"),
    (23500, "bo1_uimouse move 520 419"),
    (24500, "bo1_mod_fov"),
    (25000, "bo1_itemkey options_graphics {item} 200"),
    (25500, "cg_fov"),
]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--map", default="zombie_theater")
    ap.add_argument("--item", type=int, default=142)
    args = ap.parse_args()
    repo = Path(__file__).resolve().parents[2]
    exe = repo / "build/linux-native/bin/BO1Zombies"
    if not exe.exists():
        print(f"SKIP: {exe} not built (./run.sh linux)")
        return 0
    with tempfile.TemporaryDirectory(prefix="bo1-slider-drag-") as d:
        home = Path(d)
        for sub in ("data/openbo1/main", "data/openbo1/players", "home", "glcache"):
            (home / sub).mkdir(parents=True)
        commands = ";".join(f"{ms}:{cmd.format(item=args.item)}" for ms, cmd in STEPS)
        env_args = ["-u", "WAYLAND_DISPLAY", "-u", "DISPLAY", "DBUS_SESSION_BUS_ADDRESS=unix:path=/dev/null",
                    "SDL_AUDIODRIVER=dummy", f"XDG_DATA_HOME={home}/data", f"XDG_CONFIG_HOME={home}/home",
                    f"__GL_SHADER_DISK_CACHE_PATH={home}/glcache", f"BO1_GAME_DIR={exe.parent}"]
        cmd = ["systemd-run", "--user", "--scope", "-q", "-p", "MemoryMax=6G", "-p", "MemorySwapMax=0",
               "/usr/bin/env", *env_args, "timeout", "-k", "10", "180", str(exe),
               "+set", "fs_h", f"{home}/data/openbo1", "+set", "logfile", "2", "+set", "net_ip", "127.0.0.1",
               "+set", "bo1_zombies", "1", "+set", "bo1_zombies_map", args.map, "+set", "bo1_headless", "1",
               "+set", "bo1_headless_client", "1", "+set", "bo1_autoquit", "60000", "+set", "bo1_uidrive", "1",
               "+set", "bo1_menudump", "options_graphics", "+set", "bo1_shots", "20500",
               "+set", "bo1_clientCommands", commands]
        out = subprocess.run(cmd, capture_output=True, text=True, errors="replace").stdout
    failures = []
    if "BO1_HEADLESS CRASH" in out:
        failures.append("the game crashed:\n" + "\n".join(l for l in out.splitlines() if "BO1_HEADLESS" in l))
    m = re.search(r"bo1_menudump: options_graphics/(\d+) \S+ type 8 .*dvar 'bo1_mod_fov'", out)
    if m and int(m.group(1)) != args.item:
        failures.append(f"the field of view slider is item {m.group(1)} now, not {args.item} (pass --item)")
    if "bo1_itemkey: cursor" not in out or "capture active" not in out:
        failures.append("mouse 1 on the slider thumb did not start a drag")
    values = [float(v) for v in re.findall(r'"bo1_mod_fov" is: "([0-9.]+)"', out)]
    if len(values) < 2 or not (65.0 < values[0] < values[1] <= 120.0):
        failures.append(f"dragging right did not raise the field of view within 65-120: {values}")
    fov = re.findall(r'"cg_fov" is: "([0-9.]+)"', out)
    if not fov or not values or abs(float(fov[-1]) - round(values[-1])) > 1.0:
        failures.append(f"cg_fov {fov} does not follow bo1_mod_fov {values}")
    if failures:
        print("FAIL: " + "\nFAIL: ".join(failures))
        return 1
    print(f"PASS: slider drag {values} -> cg_fov {fov[-1]}, no crash")
    return 0


if __name__ == "__main__":
    sys.exit(main())

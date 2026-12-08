"""World at War map rendering regression test (headless renderer, real GPU).

Guards defects found on the custom maps:
  * Header-only / placeholder images resolved to the engine's file of the same name, a different picture when the
    sizes differ: fxt_smk_gen (WaW 256x256, 2x2 tiles; engine 512x256) made every zombie rise draw hard-edged smoke
    sheets and "pyramids". WaW's own copy must be used: the image log must show fxt_smk_gen from WaW files.
  * The reverse must not happen: a WaW material that shadows an engine material (fonts/gamefonts_pc) keeps the
    engine's picture, or every HUD text drawn with the engine's glyph table is garbled.
  * The rise effect is drawn in front of the camera (fxTest) and captured, so the run exercises the converted effect
    and its WaW textures (screenshots stay in the temporary profile for inspection with --keep).

Usage: python3 tests/runtime/t4_render_test.py   (exit 77 when the maps are not staged)
"""

import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

RISE_FX = "maps/mp_maps/fx_mp_zombie_body_dirt_billowing"


def run(game_dir, mod, map_name, profile, extra, env_extra, seconds=45):
    env = os.environ.copy()
    env.update(XDG_DATA_HOME=str(profile), BO1_GAME_DIR=str(game_dir), BO1_T4_IMAGE_LOG="1",
               SDL_AUDIODRIVER="dummy", DBUS_SESSION_BUS_ADDRESS="unix:path=/dev/null")
    env.update(env_extra)
    command = [
        "systemd-run", "--user", "--scope", "-q", "-p", "MemoryMax=8G", "-p", "MemorySwapMax=0",
        str(game_dir / "BO1Zombies"), "+set", "fs_h", str(profile / "openbo1"), "+set", "logfile", "2",
        "+set", "net_ip", "127.0.0.1", "+set", "bo1_zombies", "1", "+set", "bo1_headless", "1",
        "+set", "bo1_headless_client", "1", "+set", "bo1_autoquit", str(seconds * 1000),
        "+set", "fs_game", f"mods/{mod}", "+set", "bo1_zombies_map", map_name, "+set", "sv_cheats", "1",
    ] + extra
    result = subprocess.run(command, cwd=game_dir, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            timeout=seconds + 240)
    return result.returncode, result.stdout.decode("latin-1")


def main():
    repo = Path(__file__).resolve().parents[2]
    game_dir = repo / "build/linux-native/bin"
    if not (game_dir / "BO1Zombies").exists() or not (game_dir / "mods/Alcatraz").is_dir():
        print("t4_render_test: SKIP (engine or mods/Alcatraz not staged)")
        return 77
    failures = []
    with tempfile.TemporaryDirectory(prefix="bo1-t4-render-") as directory:
        profile = Path(directory) / "alcatraz"
        commands = ("14000:god;15000:fxSetTestPosition;15500:fxTest " + RISE_FX +
                    " 1;16300:screenshot silent;16700:screenshot silent;17100:screenshot silent")
        code, log = run(game_dir, "Alcatraz", "water", profile, ["+set", "bo1_clientCommands", commands], {})
        if code:
            failures.append(f"Alcatraz run exited {code}")
        if not re.search(r"t4: image t4/img/fxt_smk_gen from World at War files \(256x256\)", log):
            failures.append("fxt_smk_gen was not taken from World at War's files")
        if re.search(r"t4: image \S*gamefonts_pc from World at War files", log):
            failures.append("gamefonts_pc was replaced by World at War's picture (engine HUD text garbles)")
        shots = sorted(profile.glob("**/screenshots/shot*"))
        if len(shots) < 3:
            failures.append(f"only {len(shots)} rise effect screenshots")

        if (game_dir / "mods/nazi_zombie_town").is_dir():
            code, log = run(game_dir, "nazi_zombie_town", "nazi_zombie_town", Path(directory) / "town", [], {}, 25)
            if re.search(r"t4: image \S*gamefonts_pc from World at War files", log):
                failures.append("Town: gamefonts_pc replaced by World at War's picture")
        print(f"t4_render_test: {len(shots)} rise effect screenshots in {profile}")
    if failures:
        for f in failures:
            print("FAIL:", f)
        return 1
    print("t4_render_test: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())

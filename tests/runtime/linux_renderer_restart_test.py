"""Exercise windowed graphics API changes using a staged Linux build and local game data."""

import os
from pathlib import Path
import struct
import subprocess
import tempfile
import time


def wait_for(game, log, message, count=1):
    deadline = time.monotonic() + 45
    needle = message.encode()
    while time.monotonic() < deadline and game.poll() is None:
        if log.read_bytes().count(needle) >= count:
            return
        time.sleep(0.2)
    tail = log.read_text(errors="replace").splitlines()[-30:]
    raise RuntimeError(f"Expected {count} occurrences of {message!r}, exit={game.poll()}\n" + "\n".join(tail))


def send(game, *commands):
    game.stdin.write("\n".join(commands) + "\n")
    game.stdin.flush()


def check_render_size(game, log, profile, name, width, height):
    send(game, f"screenshot {name}")
    wait_for(game, log, f"Wrote screenshots/{name}.tga")
    shot = profile / f"openbo1/main/screenshots/{name}.tga"
    actual = struct.unpack_from("<HH", shot.read_bytes(), 12)
    if actual != (width, height):
        raise RuntimeError(f"{name} was rendered at {actual}, expected {(width, height)}")


def main():
    repo = Path(__file__).resolve().parents[2]
    with tempfile.TemporaryDirectory(prefix="bo1-renderer-restart-") as directory:
        profile = Path(directory)
        config = profile / "openbo1/players/config.cfg"
        config.parent.mkdir(parents=True)
        initial_backend = 'seta r_rhi "opengl"'
        config.write_text(f'{initial_backend}\nseta r_fullscreen "1"\nseta r_customMode "640x480"\n')
        loose_assets = profile / "openbo1/main"
        loose_assets.mkdir()
        loose_name = "openbo1_" + "file_lookup_" * 7 + "probe.cfg"
        (loose_assets / loose_name).touch()

        env = os.environ.copy()
        env.update(XDG_DATA_HOME=directory, SDL_VIDEO_DRIVER="offscreen", SDL_AUDIO_DRIVER="dummy")
        log = profile / "launch.log"
        with log.open("wb") as output, subprocess.Popen(
            ["tools/play_zombies.sh", "+set", "bo1_autoquit", "180000", "+set", "com_maxfps", "35"],
            cwd=repo, env=env, stdin=subprocess.PIPE, stdout=output, stderr=subprocess.STDOUT, text=True,
        ) as game:
            try:
                wait_for(game, log, "Graphics API opengl selected opengl")
                wait_for(game, log, "SDL window switched to fullscreen mode")
                wait_for(game, log, "CL_InitCGame:")
                send(game, "dir accuracy/aivsai accu")
                wait_for(game, log, "default.accu\n")
                send(game, 'fdir "openbo1_*PROBE.CFG"')
                wait_for(game, log, f"{loose_name}\n")
                send(game, "set r_fullscreen 0", "vid_restart")
                wait_for(game, log, "SDL window switched to windowed mode.")
                check_render_size(game, log, profile, "initial-size", 640, 480)
                send(game, "set r_customMode 800x600", "vid_restart")
                check_render_size(game, log, profile, "custom-size", 800, 600)
                send(game, "set r_fullscreen 1", "vid_restart")
                wait_for(game, log, "SDL window switched to fullscreen mode", 2)
                send(game, "set r_fullscreen 0", "vid_restart")
                wait_for(game, log, "SDL window switched to windowed mode.", 2)
                check_render_size(game, log, profile, "restored-size", 800, 600)
                if 'vision/\\0\\' in log.read_text(errors="replace"):
                    raise RuntimeError("The asset loader used a serialized settings string as a vision asset name")
                send(game, "set r_rhi vulkan", "vid_restart")
                wait_for(game, log, "Graphics API vulkan selected vulkan")
                wait_for(game, log, "CL_InitCGame:", 2)
                send(game, "set r_rhi opengl", "vid_restart")
                wait_for(game, log, "Graphics API opengl selected opengl", 2)
                wait_for(game, log, "CL_InitCGame:", 3)
                send(game, "set r_rhi metal", "vid_restart")
                wait_for(game, log, "Couldn't start metal. Restoring opengl.")
                wait_for(game, log, "CL_InitCGame:", 4)
                send(game, "screenshotJpeg restart")
                wait_for(game, log, "Wrote screenshots/restart.jpg")
                shot = profile / "openbo1/main/screenshots/restart.jpg"
                if not shot.read_bytes().startswith(b"\xff\xd8"):
                    raise RuntimeError("The restarted renderer did not write a JPEG screenshot")
                send(game, "quit")
                if game.wait(timeout=20) != 0:
                    raise RuntimeError(f"The engine exited with status {game.returncode}")
                settings = config.read_text().splitlines()
                if initial_backend not in settings:
                    raise RuntimeError("The recovered backend was not saved to the graphics configuration")
                if 'seta r_fullscreen "0"' not in settings:
                    raise RuntimeError("The restored windowed mode was not saved to the graphics configuration")
            finally:
                if game.poll() is None:
                    game.kill()
    print("PASS: Linux custom resolution, fullscreen round trip, renderer restarts and screenshot")


if __name__ == "__main__":
    main()

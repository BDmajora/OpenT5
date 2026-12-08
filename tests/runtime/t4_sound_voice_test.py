"""World at War map audio regression test (headless client with sound, test player fighting at round 10).

Guards the defects that made World at War custom maps go silent as a round went on:
  * Converted aliases had teamPitchMod / teamVolMod 0, so every positioned sound of the player's own team played at
    the minimum frequency ratio and held its voice for minutes: weapon foley chained from each shot filled all 64
    loaded voices (Alcatraz: weap_colt_move_plr_l/r x29 each) and new sounds could not start.
  * Imported xWMA clips were decoded by an external process on one worker thread at every play; they are now
    transcoded to native MS ADPCM at load (cached in <fs_homepath>/t4cache/sound).

Fails when: an alias converts with non-neutral team modifiers; an imported xWMA clip is left for the runtime decoder;
one alias holds MAX_SAME_ALIAS voices or more; the loaded-voice pool stays full for SATURATED_WINDOWS consecutive
5-second windows; the mixer underruns; the captured mix is silent for a whole window after the first minute; or the
second load does not read every transcoded clip back from the cache.

Usage: python3 tests/runtime/t4_sound_voice_test.py [mod folder] [map] [seconds]
Default: Alcatraz / water if present in build/linux-native/bin/mods, else nazi_zombie_town. Exit 77 = no map.
Needs no display or audio device (SDL disk audio driver, headless renderer).
"""

import os
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

MAX_SAME_ALIAS = 24
SATURATED_WINDOWS = 6
POOL = 64

CANDIDATES = [("Alcatraz", "water"), ("nazi_zombie_town", "nazi_zombie_town")]


def run(binary, game_dir, mod, map_name, seconds, profile, audio, extra_env=None):
    env = os.environ.copy()
    env.update(
        XDG_DATA_HOME=str(profile), BO1_GAME_DIR=str(game_dir), BO1_SND_STATS="1", BO1_FRAME_STATS="1",
        SDL_AUDIODRIVER="disk", SDL_AUDIO_DISK_OUTPUT_FILE=str(audio), DBUS_SESSION_BUS_ADDRESS="unix:path=/dev/null",
        BO1_T4_ALIAS_DUMP="_",  # every converted alias name contains '_' in practice; the dump checks team modifiers
    )
    env.update(extra_env or {})
    command = [
        "systemd-run", "--user", "--scope", "-q", "-p", "MemoryMax=8G", "-p", "MemorySwapMax=0",
        str(binary), "+set", "fs_h", str(profile / "openbo1"), "+set", "logfile", "2", "+set", "net_ip", "127.0.0.1",
        "+set", "bo1_zombies", "1", "+set", "bo1_headless", "1", "+set", "bo1_headless_client", "1",
        "+set", "bo1_headless_sound", "1", "+set", "bo1_headless_sound_output", "1",
        "+set", "bo1_autoquit", str(seconds * 1000), "+set", "fs_game", f"mods/{mod}",
        "+set", "bo1_zombies_map", map_name, "+set", "sv_cheats", "1",
        "+set", "bo1_testclient", "1", "+set", "bo1_testclient_fight", "1", "+set", "bo1_testclient_god", "1",
        "+set", "bo1_testclient_round", "10",
    ]
    result = subprocess.run(command, cwd=game_dir, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            timeout=seconds + 240)
    return result.returncode, result.stdout.decode("latin-1")


def silent_windows(audio, skip_seconds=60, window_seconds=10, rate=48000, channels=2):
    data = audio.read_bytes()
    frame = 4 * channels
    step = rate * window_seconds * frame
    silent = []
    for offset in range(skip_seconds * rate * frame, len(data) - step + 1, step):
        chunk = data[offset:offset + step]
        values = struct.unpack(f"<{len(chunk) // 4}f", chunk)
        peak = max(abs(v) for v in values[::7])
        if peak < 1e-4:
            silent.append(offset // (rate * frame))
    return silent


def main():
    repo = Path(__file__).resolve().parents[2]
    game_dir = repo / "build/linux-native/bin"
    binary = game_dir / "BO1Zombies"
    if len(sys.argv) >= 3:
        mod, map_name = sys.argv[1], sys.argv[2]
    else:
        found = [c for c in CANDIDATES if (game_dir / "mods" / c[0]).is_dir()]
        if not found:
            print("t4_sound_voice_test: SKIP (no World at War map in build/linux-native/bin/mods)")
            return 77
        mod, map_name = found[0]
    seconds = int(sys.argv[3]) if len(sys.argv) >= 4 else 240
    if not binary.exists():
        print("t4_sound_voice_test: SKIP (engine not built)")
        return 77

    failures = []
    with tempfile.TemporaryDirectory(prefix="bo1-t4-sound-") as directory:
        profile = Path(directory)
        audio = profile / "audio.raw"
        code, log = run(binary, game_dir, mod, map_name, seconds, profile, audio)
        (Path(directory).parent / "t4_sound_voice_test.log").write_text(log, errors="replace")
        if code != 0:
            failures.append(f"game exited with {code}")

        team = re.findall(r"^t4 alias (\S+): .* team (\d+)/(\d+) ", log, re.M)
        bad_team = [name for name, vol, pitch in team if (vol, pitch) != ("65535", "32767")]
        if not team:
            failures.append("no converted aliases were dumped (map did not load?)")
        if bad_team:
            failures.append(f"{len(bad_team)} aliases with non-neutral team modifiers, e.g. {bad_team[:3]}")

        transcodes = re.findall(r"t4: (\d+) imported xWMA sounds -> MS ADPCM \((\d+) from cache, (\d+) silent, (\d+) left", log)
        if any(int(left) for _, _, _, left in transcodes):
            failures.append(f"imported xWMA clips left for the runtime decoder: {transcodes}")

        voices = [int(v) for v in re.findall(r"^frame_stats: fps .* snd voices (\d+)", log, re.M)]
        if len(voices) < seconds // 10:
            failures.append(f"only {len(voices)} frame_stats windows (game did not run long enough)")
        run_length = longest = 0
        for v in voices:
            run_length = run_length + 1 if v >= POOL else 0
            longest = max(longest, run_length)
        if longest >= SATURATED_WINDOWS:
            failures.append(f"voice pool full for {longest} consecutive 5 s windows")

        worst = ("", 0)
        for line in re.findall(r"^frame_stats: voices in use:(.*)$", log, re.M):
            for name, count in re.findall(r"(\S+?)x(\d+)(?=\s|$)", line):
                if int(count) > worst[1]:
                    worst = (name, int(count))
        if worst[1] >= MAX_SAME_ALIAS:
            failures.append(f"alias {worst[0]} held {worst[1]} voices at once")

        underruns = sum(int(u) for u in re.findall(r"underruns (\d+)", log))
        if underruns:
            failures.append(f"{underruns} mixer underruns")

        if audio.exists():
            quiet = silent_windows(audio)
            if quiet:
                failures.append(f"silent 10 s windows at {quiet[:5]} s")
        else:
            failures.append("no audio captured")

        # Second load with the same profile: every transcoded clip must come from the cache.
        code2, log2 = run(binary, game_dir, mod, map_name, 30, profile, profile / "audio2.raw")
        for total, cached, silent, _ in re.findall(
                r"t4: (\d+) imported xWMA sounds -> MS ADPCM \((\d+) from cache, (\d+) silent, (\d+) left", log2):
            if int(cached) + int(silent) != int(total):
                failures.append(f"second load decoded again: {total} clips, {cached} cached, {silent} silent")

        print(f"t4_sound_voice_test: {mod}/{map_name} {seconds}s: {len(team)} aliases, transcodes {transcodes}, "
              f"peak voices {max(voices or [0])}, longest full run {longest}, worst alias {worst}, underruns {underruns}")
    if failures:
        for f in failures:
            print("FAIL:", f)
        return 1
    print("t4_sound_voice_test: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())

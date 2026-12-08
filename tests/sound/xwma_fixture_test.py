"""Build an original WMA tone and send its encoded packets through the mixer."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def main():
    if not all(shutil.which(program) for program in ("ffmpeg", "ffprobe")):
        print("FFmpeg and ffprobe are required to generate the xWMA fixture")
        return 77

    with tempfile.TemporaryDirectory(prefix="xwma-tone-") as root:
        root = Path(root)
        encoded, packets, pcm, extra = (root / name for name in ("tone.asf", "packets", "pcm", "extra"))
        ffmpeg = ["ffmpeg", "-nostdin", "-v", "error"]
        subprocess.run([*ffmpeg, "-f", "lavfi", "-i", "sine=frequency=523:sample_rate=44100:duration=0.5",
                        "-c:a", "wmav2", "-b:a", "48k", str(encoded)], check=True)
        metadata = json.loads(subprocess.check_output(
            ["ffprobe", "-v", "error", "-show_entries", "stream=extradata:packet=size", "-show_data",
             "-of", "json", str(encoded)]))
        sizes = {int(packet["size"]) for packet in metadata["packets"]}
        if len(sizes) != 1:
            raise ValueError(f"Expected fixed-size WMA packets, got {sizes}")
        extra.write_bytes(bytes.fromhex(" ".join(
            line.split(":", 1)[1].strip().split("  ", 1)[0]
            for line in metadata["streams"][0]["extradata"].splitlines() if line.strip())))
        subprocess.run([*ffmpeg, "-i", str(encoded), "-map", "0:a:0", "-c", "copy", "-f", "data", str(packets)],
                       check=True)
        subprocess.run([*ffmpeg, "-i", str(encoded), "-map", "0:a:0", "-c:a", "pcm_s16le", "-f", "s16le", str(pcm)],
                       check=True)
        subprocess.run([sys.argv[1], "--xwma", str(packets), str(pcm), str(extra), str(sizes.pop())],
                       check=True, timeout=20)
    return 0


if __name__ == "__main__":
    sys.exit(main())

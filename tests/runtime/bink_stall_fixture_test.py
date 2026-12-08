"""Supply raw decoder output to test an audio stall independently of local game assets."""

import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import textwrap


with tempfile.TemporaryDirectory(prefix="bo1-cinematic-stall-") as directory:
    root = Path(directory)
    clip = root / "fixture.bik"
    # Header metadata only. The child fixture supplies the decoded frames.
    clip.write_bytes(struct.pack("<4s10I", b"BIKi", 36, 12, 0, 12, 15, 17, 30, 1, 0x100000, 1))
    decoder = root / "ffmpeg"
    decoder.write_text(f"#!{sys.executable}\n" + textwrap.dedent("""\
        import struct
        import sys
        import time

        if "-vn" in sys.argv:
            sys.stdout.buffer.write(struct.pack("<hh", 2000, -2000) * 4096)
            sys.stdout.buffer.flush()
            time.sleep(20)
        elif "-version" not in sys.argv:
            if "yuva420p" not in sys.argv:
                raise SystemExit(1)
            planes = ((32, 255), (90, 72), (170, 72), (218, 255))
            frame = b"".join(bytes([value]) * size for value, size in planes)
            sys.stdout.buffer.write(frame * 12)
        """))
    decoder.chmod(0o700)
    env = dict(os.environ, PATH=f"{root}{os.pathsep}{os.environ.get('PATH', '')}", SDL_AUDIO_DRIVER="dummy")
    subprocess.run([sys.argv[1], str(clip), "audio", "synthetic"], env=env, timeout=9, check=True)

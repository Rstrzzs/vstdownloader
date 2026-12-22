"""Regenerate the entirely original synthetic QA MP3; FFmpeg is an offline maintainer tool ONLY.
Run here: python generate_beat.py
Tests read the checked-in base64 fixture and do not require FFmpeg, third-party music or a network.
"""
import base64
import math
from pathlib import Path
import struct
import subprocess
import tempfile
import wave

SR = 16000
TAU = 2 * math.pi
tune = (0, 0, 5, 7, 0, 5, 7, 0)  # C major cadence
rng = 2026
pcm = bytearray()
for n in range(16 * SR):
    t = n / SR
    bar = int(t / 2)
    d = tune[bar]
    u = t % 2
    fade = min(1., u / .015, (2. - u) / .04)
    v = 0.
    for offset, level in zip((0, 12, 16, 19), (.24, .12, .10, .09)):
        f = 440 * 2 ** ((48 + d + offset - 69) / 12)
        v += level * math.sin(TAU * f * u) * fade
    if t >= .11:
        q = (t - .11) % .5   # click every 500 ms = 120 BPM
        rng = (1664525 * rng + 1013904223) & 0xFFFFFFFF
        if q < .055:
            v += .43 * (rng / 2147483648 - 1) * math.exp(-q / .012)
    pcm.extend(struct.pack("<h", round(32767 * max(-1, min(1, v)))))

with tempfile.TemporaryDirectory() as tmp:
    wav, mp3 = Path(tmp) / "in.wav", Path(tmp) / "fixture.mp3"
    with wave.open(str(wav), "wb") as w:
        w.setparams((1, 2, SR, 0, "NONE", "not compressed"))
        w.writeframes(pcm)
    subprocess.run(["ffmpeg", "-v", "error", "-i", str(wav), "-map_metadata", "-1",
                    "-c:a", "libmp3lame", "-b:a", "32k", str(mp3)], check=True)
    data = base64.b64encode(mp3.read_bytes()).decode("ascii")
    Path(__file__).with_name("c_major_120.mpeg3.b64").write_text(
        "\n".join(data[i:i+100] for i in range(0, len(data), 100)) + "\n", encoding="ascii")

#!/usr/bin/env python3
import json
import os
import subprocess
import time
import urllib.request
import wave
from pathlib import Path

BASE = os.environ.get(
    "SDRPP_DEBUG_URL",
    f"http://localhost:{os.environ.get('SDRPP_HTTP_PORT', '8085')}",
)
OUT = Path(os.environ.get("SDRPP_CAPTURE_DIR", "/captures"))
DISPLAY = os.environ.get("SDRPP_DISPLAY", ":99")
OUT.mkdir(parents=True, exist_ok=True)
RECORDING = Path("/src/e2e/recordings/tetra_sample.wav")


def request(path, data=None):
    body = json.dumps(data).encode() if data is not None else None
    req = urllib.request.Request(BASE + path, data=body, headers={"Content-Type": "application/json"})
    with urllib.request.urlopen(req, timeout=5) as response:
        raw = response.read().decode()
    try:
        return json.loads(raw)
    except json.JSONDecodeError:
        return {"status": raw}


def fft_count():
    return int(request("/proc/waterfall/fft_count"))


request("/proc/source/type", "File")
request("/module/File%20Source/command", {"cmd": "set_filename", "args": str(RECORDING)})
request("/sdr/start")
deadline = time.time() + 20
while time.time() < deadline:
    if request("/sdr/status").get("playing"):
        break
    time.sleep(0.1)
else:
    raise RuntimeError("SDR playback did not start")

before = fft_count()
time.sleep(2)
after = fft_count()
if after <= before:
    raise RuntimeError(f"waterfall did not advance: {before} -> {after}")

with wave.open(str(RECORDING), "rb") as wav:
    input_frames = wav.getnframes()
    input_rate = wav.getframerate()
    input_channels = wav.getnchannels()
    input_width = wav.getsampwidth()

png = OUT / "waterfall.png"
subprocess.run([
    "ffmpeg", "-loglevel", "error", "-f", "x11grab", "-video_size", "1280x800",
    "-i", DISPLAY, "-frames:v", "1", "-y", str(png),
], check=True)
metrics = {
    "input": {
        "file": str(RECORDING),
        "bytes": RECORDING.stat().st_size,
        "frames": input_frames,
        "sample_rate": input_rate,
        "channels": input_channels,
        "sample_width_bytes": input_width,
    },
    "output": {
        "fft_count_before": before,
        "fft_count_after": after,
        "fft_delta": after - before,
        "png": str(png),
        "png_bytes": png.stat().st_size,
    },
}
(OUT / "waterfall.json").write_text(json.dumps(metrics, indent=2) + "\n")
print(json.dumps(metrics, indent=2))

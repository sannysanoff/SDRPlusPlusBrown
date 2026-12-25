#!/usr/bin/env python3
import json
import os
import subprocess
import time
import urllib.error
import urllib.request
import wave
from pathlib import Path

BASE = os.environ.get(
    "SDRPP_DEBUG_URL",
    f"http://localhost:{os.environ.get('SDRPP_HTTP_PORT', '8085')}",
)
OUT = Path(os.environ.get("SDRPP_CAPTURE_DIR", "/captures"))
DISPLAY = os.environ.get("SDRPP_DISPLAY", ":99")
RECORDING = Path(os.environ.get("SDRPP_RECORDING", "/src/e2e/recordings/tetra_sample.wav"))


def request(path, data=None, raw=False):
    if raw:
        body = data.encode() if isinstance(data, str) else data
        content_type = "text/plain"
    else:
        body = json.dumps(data).encode() if data is not None else None
        content_type = "application/json"
    req = urllib.request.Request(BASE + path, data=body, headers={"Content-Type": content_type})
    try:
        with urllib.request.urlopen(req, timeout=5) as response:
            text = response.read().decode()
    except urllib.error.HTTPError as error:
        detail = error.read().decode(errors="replace")
        raise RuntimeError(f"{path}: HTTP {error.code}: {detail}") from error
    except urllib.error.URLError as error:
        raise RuntimeError(f"{path}: {error.reason}") from error
    try:
        result = json.loads(text)
    except json.JSONDecodeError:
        result = text
    if isinstance(result, dict) and "error" in result:
        raise RuntimeError(f"{path}: {result['error']}")
    return result


def read_count(path):
    value = request(path)
    if isinstance(value, dict):
        value = value.get("samples", value.get("value"))
    if isinstance(value, bool) or not isinstance(value, int):
        raise RuntimeError(f"invalid count from {path}: {value!r}")
    if value < 0:
        raise RuntimeError(f"negative count from {path}: {value}")
    return value


def fft_count():
    return read_count("/proc/waterfall/fft_count")


def audio_sample_count():
    return read_count("/proc/null_audio_sink/samples")


def file_source_status():
    return request("/module/File%20Source/command", {"cmd": "get_status"})


def validate_file_source_status(response, expected):
    if not isinstance(response, dict) or response.get("status") != "ok":
        raise RuntimeError(f"File Source status failed: {response}")
    if response.get("filename") != expected or response.get("valid") is not True or response.get("running") is not True:
        raise RuntimeError(f"File Source is not playing the requested input: {response}")
    samples = response.get("samples_read")
    if isinstance(samples, bool) or not isinstance(samples, int) or samples < 0:
        raise RuntimeError(f"invalid File Source sample count: {samples!r}")
    return samples


def wait_for_file_source(expected):
    deadline = time.monotonic() + 10
    last_error = None
    while True:
        try:
            return validate_file_source_status(file_source_status(), expected)
        except RuntimeError as error:
            last_error = error
        if time.monotonic() >= deadline:
            raise RuntimeError(f"File Source did not start the requested input: {last_error}")
        time.sleep(0.1)


def validate_stream():
    response = request("/streams")
    streams = response.get("streams", []) if isinstance(response, dict) else []
    radio = next((stream for stream in streams if stream.get("name") == "Radio"), None)
    if not radio or radio.get("sink") != "NullAudioSink" or radio.get("running") is not True:
        raise RuntimeError(f"Radio is not actively routed to NullAudioSink: {response}")


def expect_ok(response, label):
    if isinstance(response, dict):
        if response.get("status") != "ok":
            raise RuntimeError(f"{label} failed: {response}")
    elif response != "ok":
        raise RuntimeError(f"{label} failed: {response!r}")


def expect_action(response, action, label):
    if not isinstance(response, dict) or response.get("action") != action:
        raise RuntimeError(f"{label} failed: {response}")


def validate_selection(source, filename, module_response, expected):
    if source != "File" or filename != expected:
        raise RuntimeError(f"selected source/filename mismatch: {source!r} {filename!r}")
    if not isinstance(module_response, dict) or module_response.get("filename") != expected:
        raise RuntimeError(f"File Source filename mismatch: {module_response}")


def read_selection():
    return (
        request("/proc/source/type"),
        request("/proc/source/filename"),
        request("/module/File%20Source/command", {"cmd": "get_filename"}),
    )


def wait_for_selection():
    deadline = time.monotonic() + 10
    last_error = None
    while True:
        try:
            selection = read_selection()
            validate_selection(*selection, str(RECORDING))
            return selection
        except RuntimeError as error:
            last_error = error
        if time.monotonic() >= deadline:
            raise RuntimeError(f"selected source did not stabilize: {last_error}")
        time.sleep(0.1)


def validate_observation(fft_before, fft_after, audio_before, audio_after):
    if fft_after <= fft_before:
        raise RuntimeError(f"waterfall did not advance: {fft_before} -> {fft_after}")
    if audio_after <= audio_before:
        raise RuntimeError(f"audio input did not advance: {audio_before} -> {audio_after}")


def validate_png(path):
    with path.open("rb") as image:
        if image.read(8) != b"\x89PNG\r\n\x1a\n":
            raise RuntimeError(f"capture is not a PNG: {path}")
    if path.stat().st_size <= 8:
        raise RuntimeError(f"capture PNG is empty: {path}")


def main():
    with wave.open(str(RECORDING), "rb") as wav:
        input_frames = wav.getnframes()
        input_rate = wav.getframerate()
        input_channels = wav.getnchannels()
        input_width = wav.getsampwidth()
    if min(input_frames, input_rate, input_channels, input_width) <= 0:
        raise RuntimeError("recording has no playable audio frames")

    expect_ok(request("/proc/source/type", "File", raw=True), "source selection")
    expect_ok(
        request("/module/File%20Source/command", {"cmd": "set_filename", "args": str(RECORDING)}),
        "filename setup",
    )
    wait_for_selection()
    expect_ok(
        request("/sink/select", {"stream": "Radio", "sink": "NullAudioSink"}),
        "audio sink selection",
    )
    expect_action(request("/sdr/start"), "sdr_start", "start playback")
    deadline = time.monotonic() + 20
    while time.monotonic() < deadline:
        if request("/sdr/status").get("playing") is True:
            break
        time.sleep(0.1)
    else:
        raise RuntimeError("SDR playback did not start")

    validate_stream()
    source_before = wait_for_file_source(str(RECORDING))
    fft_before = fft_count()
    audio_before = audio_sample_count()
    time.sleep(2)
    fft_after = fft_count()
    audio_after = audio_sample_count()
    source_after = validate_file_source_status(file_source_status(), str(RECORDING))
    validate_observation(fft_before, fft_after, audio_before, audio_after)
    if source_after <= source_before:
        raise RuntimeError(f"File Source input did not advance: {source_before} -> {source_after}")
    if request("/sdr/status").get("playing") is not True:
        raise RuntimeError("SDR playback stopped during capture")
    validate_stream()
    validate_selection(*read_selection(), str(RECORDING))

    OUT.mkdir(parents=True, exist_ok=True)
    png = OUT / "waterfall.png"
    subprocess.run([
        "ffmpeg", "-loglevel", "error", "-f", "x11grab", "-video_size", "1280x800",
        "-i", DISPLAY, "-frames:v", "1", "-y", str(png),
    ], check=True)
    validate_png(png)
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
            "fft_count_before": fft_before,
            "fft_count_after": fft_after,
            "fft_delta": fft_after - fft_before,
            "audio_samples_before": audio_before,
            "audio_samples_after": audio_after,
            "audio_samples_delta": audio_after - audio_before,
            "file_source_samples_before": source_before,
            "file_source_samples_after": source_after,
            "file_source_samples_delta": source_after - source_before,
            "png": str(png),
            "png_bytes": png.stat().st_size,
        },
    }
    (OUT / "waterfall.json").write_text(json.dumps(metrics, indent=2) + "\n")
    print(json.dumps(metrics, indent=2))


if __name__ == "__main__":
    main()

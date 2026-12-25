#!/usr/bin/env python3
"""
E2E Test: Radio + TETRA shared audio sink and macOS fixes

Covers:
1. CLI `-c` flag works as a no-op on macOS/Linux without "Unknown argument".
2. No `Glfw Error 65548` from `glfwSetWindowIcon` on macOS.
3. With both `Radio` and `TETRA Demodulator` assigned to the SAME audio sink
   (`Audio`, `New Audio`, `CoreAudio` on macOS, `NullAudioSink`), pressing Play
   does not freeze the waterfall after row 1 (`/proc/waterfall/fft_count` keeps
   increasing) or hang audio/stop.
"""

import os
import sys
import time

from e2e_common import (
    SDRPPTestContext,
    STATS_MODE,
    assert_response_ok,
    get_base_config,
    http_get,
    http_post,
    parse_sample_count,
    stats,
    wait_for_playing,
)


def get_fft_count(base_url):
    resp = http_get(base_url, "/proc/waterfall/fft_count")
    if isinstance(resp, dict) and "error" in resp:
        return None
    try:
        return int(resp)
    except (TypeError, ValueError):
        return None


def wait_for_stopped(base_url, timeout=5.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        st = http_get(base_url, "/sdr/status")
        if st.get("playing") is False:
            return True
        time.sleep(0.1)
    return False


def audio_start_unavailable(ctx):
    return any(
        ctx.find_in_log(pattern)
        for pattern in ("ALSA lib", "pa_context_connect", "Jack server", "RtApi", "cannot find card")
    )


def run_sink_case(sink_name, inst_name, mod_name, idx, test_file):
    case_name = f"test_tetra_shared_sink_{sink_name}"
    cfg = get_base_config()
    cfg["frequency"] = 0.0
    cfg["sampleRate"] = 32000.0
    cfg["moduleInstances"][inst_name] = {"module": mod_name, "enabled": True}
    cfg["moduleInstances"]["TETRA Demodulator"] = {
        "module": "ch_tetra_demodulator",
        "enabled": True,
    }
    cfg["moduleInstances"]["File Source"] = {
        "module": "file_source",
        "enabled": True,
    }
    cfg["streams"]["Radio"] = {"muted": False, "sink": sink_name, "volume": 1.0}
    cfg["streams"]["TETRA Demodulator"] = {
        "muted": False,
        "sink": sink_name,
        "volume": 1.0,
    }

    with SDRPPTestContext() as ctx:
        ctx.write_configs(cfg)
        extra = ["-c"] if idx == 0 else None
        if not ctx.start(extra_args=extra):
            message = f"Failed to start SDR++ (extra_args={extra})"
            if sink_name != "NullAudioSink" and audio_start_unavailable(ctx):
                stats.test_skip(case_name, message + "; audio device unavailable")
                return True
            stats.test_fail(case_name, message)
            return False

        if sys.platform == "darwin" and idx == 0:
            err_match = ctx.find_in_log("Glfw Error 65548")
            if err_match:
                stats.test_fail(
                    "test_glfw_no_65548_macos",
                    f"Unexpected Cocoa window icon error: {err_match}",
                )
                return False
            stats.test_pass("test_cli_c_and_no_glfw_65548")

        ctx.sleep(0.3)
        resp = http_post(ctx.base_url, "/proc/source/type", "File")
        ok, msg = assert_response_ok(resp, "POST /proc/source/type", require_status=True)
        if not ok:
            stats.test_fail(case_name, msg)
            return False
        ctx.sleep(0.2)
        resp = ctx.module_cmd("File Source", "set_filename", test_file)
        ok, msg = assert_response_ok(resp, "set_filename", require_status=True)
        if not ok:
            stats.test_fail(case_name, msg)
            return False

        streams = http_get(ctx.base_url, "/streams").get("streams", [])
        stream_map = {s["name"]: s["sink"] for s in streams}
        if (
            stream_map.get("Radio") != sink_name
            or stream_map.get("TETRA Demodulator") != sink_name
        ):
            stats.test_fail(
                case_name,
                f"Expected both streams on '{sink_name}', got {stream_map}",
            )
            return False

        resp = http_get(ctx.base_url, "/sdr/start")
        if resp.get("action") != "sdr_start":
            stats.test_fail(case_name, f"Unexpected /sdr/start response: {resp}")
            return False

        if (
            sys.platform.startswith("linux")
            and sink_name == "New Audio"
            and audio_start_unavailable(ctx)
            and not ctx.find_in_log("Starting PortAudio stream")
        ):
            http_get(ctx.base_url, "/sdr/stop")
            stats.test_skip(case_name, "No PortAudio output device; playback progress not testable")
            return True

        if not wait_for_playing(ctx, 10.0):
            stats.test_fail(case_name, "SDR++ did not reach playing state after /sdr/start")
            return False

        ctx.sleep(0.5)
        fft1 = get_fft_count(ctx.base_url)
        if fft1 is None:
            stats.test_fail(case_name, "Missing /proc/waterfall/fft_count endpoint")
            return False

        samples1 = None
        if sink_name == "NullAudioSink":
            try:
                samples1 = parse_sample_count(ctx.module_cmd("NullAudioSink", "get_samples"))
            except ValueError as error:
                stats.test_fail(case_name, str(error))
                return False

        ctx.sleep(1.0)
        fft2 = get_fft_count(ctx.base_url)
        if fft2 is None or fft2 <= fft1 + 3 or fft2 <= 5:
            stats.test_fail(
                case_name,
                f"Waterfall stalled with shared sink '{sink_name}': fft1={fft1}, fft2={fft2}",
            )
            return False

        if sink_name == "NullAudioSink":
            try:
                samples2 = parse_sample_count(ctx.module_cmd("NullAudioSink", "get_samples"))
            except ValueError as error:
                stats.test_fail(case_name, str(error))
                return False
            if samples1 is None or samples2 <= samples1:
                stats.test_fail(
                    case_name,
                    f"Audio stream stalled on NullAudioSink: {samples1} -> {samples2}",
                )
                return False

        if sink_name == "NullAudioSink":
            for stream_name in ("Radio", "TETRA Demodulator"):
                selected = ctx.module_cmd("NullAudioSink", "select", stream_name)
                ok, msg = assert_response_ok(selected, f"select NullAudioSink for {stream_name}", require_status=True)
                if not ok:
                    stats.test_fail(case_name, msg)
                    return False
                try:
                    selected_samples = parse_sample_count(ctx.module_cmd("NullAudioSink", "get_samples"))
                except ValueError as error:
                    stats.test_fail(case_name, f"{stream_name}: {error}")
                    return False
            replaced = http_post(
                ctx.base_url,
                "/sink/select",
                {"stream": "TETRA Demodulator", "sink": "None"},
            )
            ok, msg = assert_response_ok(replaced, "replace TETRA NullAudioSink", require_status=True)
            if not ok:
                stats.test_fail(case_name, msg)
                return False
            ctx.sleep(0.2)
            expired = ctx.module_cmd("NullAudioSink", "get_samples")
            if expired.get("error") != "uninitialized" or "samples" in expired:
                stats.test_fail(case_name, f"replaced sink retained a sample measurement: {expired}")
                return False

        tetra_st = ctx.module_cmd("TETRA Demodulator", "get_status")
        ok, msg = assert_response_ok(tetra_st, "TETRA get_status")
        if not ok:
            stats.test_fail(case_name, msg)
            return False

        http_get(ctx.base_url, "/sdr/stop")
        if not wait_for_stopped(ctx.base_url, 5.0):
            stats.test_fail(case_name, "SDR++ failed to stop cleanly after /sdr/stop")
            return False

        stats.test_pass(case_name, f"fft_count {fft1}->{fft2}, stop clean")
        return True


def test_tetra_shared_sink():
    stats.test_start("test_tetra_shared_sink")

    test_file = os.path.join(
        os.path.dirname(os.path.abspath(__file__)), "recordings", "tetra_sample.wav"
    )
    if not os.path.exists(test_file):
        stats.test_fail("test_tetra_shared_sink", f"Test file not found: {test_file}")
        return False

    sink_cases = [
        ("NullAudioSink", "NullAudioSink", "null_audio_sink"),
        ("Audio", "Audio Sink", "audio_sink"),
        ("New Audio", "New Audio Sink", "new_portaudio_sink"),
    ]
    if sys.platform == "darwin":
        sink_cases.append(("CoreAudio", "CoreAudio Sink", "macos_coreaudio_sink"))

    failed = False
    for idx, (sink_name, inst_name, mod_name) in enumerate(sink_cases):
        stats.subsection(f"Shared sink '{sink_name}' (Radio + TETRA Demodulator)")
        if not run_sink_case(sink_name, inst_name, mod_name, idx, test_file):
            failed = True

    case_results = [r for r in stats.results if r["name"].startswith("test_tetra_shared_sink_")]
    if not case_results:
        if failed:
            stats.test_fail("test_tetra_shared_sink", "One or more shared-sink cases failed")
        else:
            stats.test_pass("test_tetra_shared_sink", "Completed; unavailable audio sinks were skipped")
    return not failed


if __name__ == "__main__":
    if not STATS_MODE:
        stats.verbose = True
        stats.section("Radio + TETRA shared audio sink and macOS fixes")

    result = test_tetra_shared_sink()
    cases = stats.results
    if cases:
        total = len(cases)
        passed = sum(r["status"] == "PASS" for r in cases)
        failed = sum(r["status"] not in ("PASS", "SKIP") for r in cases)
        skipped = sum(r["status"] == "SKIP" for r in cases)
        stats.final_summary(total, passed, failed, skipped)
    else:
        stats.final_summary(1, 1 if result else 0, 0 if result else 1)
    sys.exit(0 if result else 1)

#!/usr/bin/env python3
import json
import os
import struct
import sys
import wave
from pathlib import Path

from e2e_common import (
    SDRPPTestContext,
    STATS_MODE,
    get_base_config,
    http_get,
    http_post,
    module_cmd,
    stats,
)


def make_chunked_wav(path):
    def chunk(name, payload):
        return name + struct.pack("<I", len(payload)) + payload + (b"\0" if len(payload) % 2 else b"")

    fmt = struct.pack("<HHIIHH", 1, 2, 32000, 128000, 4, 16)
    body = b"WAVE" + chunk(b"JUNK", b"metadata") + chunk(b"fmt ", fmt) + chunk(b"data", struct.pack("<hhhh", 1, -1, 2, -2))
    Path(path).write_bytes(b"RIFF" + struct.pack("<I", len(body)) + body)
    with wave.open(str(path), "rb") as wav:
        assert wav.getframerate() == 32000
        assert wav.getnchannels() == 2
        assert wav.getnframes() == 2


def test_input_contract():
    stats.test_start("test_input_contract")
    failures = []

    def check(condition, message):
        if not condition:
            failures.append(message)

    def rejected(response, expected_error):
        return response == {"error": expected_error}

    def proc_value(response):
        return response.get("status") if isinstance(response, dict) else response

    def check_uninitialized(label):
        samples = module_cmd(ctx.base_url, "NullAudioSink", "get_samples")
        status = module_cmd(ctx.base_url, "NullAudioSink", "get_status")
        proc_samples = http_get(ctx.base_url, "/proc/null_audio_sink/samples")
        proc_status = http_get(ctx.base_url, "/proc/null_audio_sink/status")
        proc_rate = http_get(ctx.base_url, "/proc/null_audio_sink/sample_rate")
        stats.info(f"{label} NullAudioSink responses: {json.dumps(samples)} {json.dumps(status)} {json.dumps(proc_samples)} {json.dumps(proc_status)} {json.dumps(proc_rate)}")
        check(rejected(samples, "uninitialized") and "samples" not in samples, f"{label}: invalid get_samples response: {samples}")
        check(status.get("status") == "uninitialized" and "samples" not in status, f"{label}: invalid get_status response: {status}")
        check(proc_value(proc_samples) == "uninitialized", f"{label}: invalid procfs samples response: {proc_samples}")
        check(proc_value(proc_status) == "uninitialized", f"{label}: invalid procfs status response: {proc_status}")
        check(proc_value(proc_rate) == "uninitialized", f"{label}: invalid procfs sample rate response: {proc_rate}")

    cfg = get_base_config()
    cfg["moduleInstances"]["File Source"] = {"module": "file_source", "enabled": True}
    with SDRPPTestContext() as ctx:
        ctx.write_configs(cfg)
        if not ctx.start():
            stats.test_fail("test_input_contract", "Failed to start SDR++")
            return False
        temp_dir = ctx.temp_dir
        assert temp_dir is not None

        missing = module_cmd(ctx.base_url, "File Source", "set_filename", os.path.join(temp_dir, "missing.wav"))
        stats.info(f"missing WAV response: {json.dumps(missing)}")
        check(rejected(missing, "cannot open file"), f"missing WAV returned the wrong error: {missing}")

        invalid_path = os.path.join(temp_dir, "invalid.wav")
        with open(invalid_path, "wb") as invalid:
            invalid.write(b"not a WAV")
        invalid = module_cmd(ctx.base_url, "File Source", "set_filename", invalid_path)
        stats.info(f"invalid WAV response: {json.dumps(invalid)}")
        check(rejected(invalid, "truncated RIFF header"), f"invalid WAV returned the wrong error: {invalid}")

        chunked_path = os.path.join(temp_dir, "chunked.wav")
        make_chunked_wav(chunked_path)
        chunked = module_cmd(ctx.base_url, "File Source", "set_filename", chunked_path)
        chunked_status = module_cmd(ctx.base_url, "File Source", "get_status")
        stats.info(f"chunked WAV responses: {json.dumps(chunked)} {json.dumps(chunked_status)}")
        check(chunked.get("status") == "ok", f"valid chunked WAV was rejected: {chunked}")
        check(
            chunked_status.get("status") == "ok"
            and chunked_status.get("filename") == chunked_path
            and chunked_status.get("valid") is True
            and chunked_status.get("sample_rate") == 32000
            and chunked_status.get("channel_count") == 2,
            f"chunked WAV did not match decoded input: {chunked_status}",
        )

        unsupported_formats = (
            ("mono.wav", 1, 2, "File Source requires stereo WAV"),
            ("pcm32.wav", 2, 4, "File Source requires 8-bit or 16-bit PCM WAV"),
        )
        for name, channels, sample_width, expected_error in unsupported_formats:
            path = os.path.join(temp_dir, name)
            with wave.open(path, "wb") as output:
                output.setnchannels(channels)
                output.setsampwidth(sample_width)
                output.setframerate(32000)
                output.writeframes(b"\0" * (channels * sample_width * 2))
            response = module_cmd(ctx.base_url, "File Source", "set_filename", path)
            stats.info(f"unsupported WAV {name} response: {json.dumps(response)}")
            check(rejected(response, expected_error), f"unsupported WAV {name} returned the wrong error: {response}")

        riff_cases = []
        for delta in (-1, 1):
            contents = bytearray(Path(chunked_path).read_bytes())
            declared = int.from_bytes(contents[4:8], "little") + delta
            contents[4:8] = declared.to_bytes(4, "little")
            path = os.path.join(temp_dir, f"riff-size-{delta:+d}.wav")
            Path(path).write_bytes(contents)
            riff_cases.append(path)
        for path in riff_cases:
            response = module_cmd(ctx.base_url, "File Source", "set_filename", path)
            stats.info(f"RIFF size mismatch response: {json.dumps(response)}")
            check(rejected(response, "invalid RIFF size"), f"RIFF size mismatch returned the wrong error: {response}")
        preserved_status = module_cmd(ctx.base_url, "File Source", "get_status")
        check(
            preserved_status.get("filename") == chunked_path and preserved_status.get("valid") is True,
            f"rejected candidates changed reader identity: {preserved_status}",
        )

        rejected_again = module_cmd(ctx.base_url, "File Source", "set_filename", os.path.join(temp_dir, "missing.wav"))
        unchanged_module_status = module_cmd(ctx.base_url, "File Source", "get_status")
        check(
            rejected(rejected_again, "cannot open file")
            and unchanged_module_status.get("filename") == chunked_path
            and unchanged_module_status.get("valid") is True,
            f"module rejection changed reader identity: {rejected_again} {unchanged_module_status}",
        )

        selected = http_post(ctx.base_url, "/proc/source/type", "File")
        stats.info(f"select File Source procfs response: {json.dumps(selected)}")
        check(selected.get("status") == "ok", f"could not select File Source: {selected}")
        ctx.sleep(0.5)

        actual_path = http_get(ctx.base_url, "/proc/source/filename")
        stats.info(f"actual File Source procfs path: {json.dumps(actual_path)}")
        check(
            actual_path.get("status") == chunked_path,
            f"procfs reported a path other than the installed reader: {actual_path}",
        )

        invalid_procfs = http_post(ctx.base_url, "/proc/source/filename", invalid_path)
        stats.info(f"invalid procfs WAV response: {json.dumps(invalid_procfs)}")
        check(
            rejected(invalid_procfs, "truncated RIFF header"),
            f"invalid procfs WAV returned the wrong error: {invalid_procfs}",
        )
        unchanged_status = module_cmd(ctx.base_url, "File Source", "get_status")
        unchanged_filename = module_cmd(ctx.base_url, "File Source", "get_filename")
        unchanged_procfs = http_get(ctx.base_url, "/proc/source/filename")
        check(
            unchanged_status.get("filename") == chunked_path
            and unchanged_status.get("valid") is True
            and unchanged_filename.get("filename") == chunked_path
            and unchanged_procfs.get("status") == chunked_path,
            f"invalid procfs write changed reader identity: {unchanged_status} {unchanged_filename} {unchanged_procfs}",
        )

        check_uninitialized("before sink selection")

        select_null = http_post(ctx.base_url, "/sink/select", {"stream": "Radio", "sink": "NullAudioSink"})
        stats.info(f"select NullAudioSink response: {json.dumps(select_null)}")
        check(select_null.get("status") == "ok", f"could not select NullAudioSink: {select_null}")
        ctx.sleep(0.2)
        valid_samples = module_cmd(ctx.base_url, "NullAudioSink", "get_samples")
        valid_status = module_cmd(ctx.base_url, "NullAudioSink", "get_status")
        valid_proc_samples = http_get(ctx.base_url, "/proc/null_audio_sink/samples")
        valid_proc_status = http_get(ctx.base_url, "/proc/null_audio_sink/status")
        valid_proc_rate = http_get(ctx.base_url, "/proc/null_audio_sink/sample_rate")
        valid_sample_rate = valid_status.get("sample_rate")
        stats.info(f"active NullAudioSink responses: {json.dumps(valid_samples)} {json.dumps(valid_status)} {json.dumps(valid_proc_samples)} {json.dumps(valid_proc_status)} {json.dumps(valid_proc_rate)}")
        check(type(valid_samples.get("samples")) is int and valid_samples["samples"] >= 0, f"active sink did not return samples: {valid_samples}")
        check(
            valid_status.get("status") in ("idle", "active")
            and type(valid_status.get("samples")) is int
            and valid_status["samples"] >= 0
            and isinstance(valid_sample_rate, (int, float))
            and valid_sample_rate > 0,
            f"active sink did not return a valid status: {valid_status}",
        )
        check(
            str(proc_value(valid_proc_samples)).isdigit()
            and proc_value(valid_proc_status) in ("idle", "active")
            and isinstance(proc_value(valid_proc_rate), (int, float))
            and proc_value(valid_proc_rate) > 0,
            f"active sink procfs measurements are invalid: {valid_proc_samples} {valid_proc_status} {valid_proc_rate}",
        )

        select_none = http_post(ctx.base_url, "/sink/select", {"stream": "Radio", "sink": "None"})
        stats.info(f"replace NullAudioSink response: {json.dumps(select_none)}")
        check(select_none.get("status") == "ok", f"could not replace NullAudioSink: {select_none}")
        ctx.sleep(0.2)
        check_uninitialized("after sink replacement")

        procfs = http_post(ctx.base_url, "/proc/not_registered", "value")
        stats.info(f"missing procfs response: {json.dumps(procfs)}")
        check(
            rejected(procfs, "procfs write failed: {'status': 'not found'}"),
            f"missing procfs returned the wrong error: {procfs}",
        )
        if failures:
            ctx._print_log_tail(6000)

    if failures:
        stats.test_fail("test_input_contract", "; ".join(failures))
        return False
    stats.test_pass("test_input_contract", "invalid inputs rejected; chunked WAV decoded; missing measurements explicit")
    return True


if __name__ == "__main__":
    if not STATS_MODE:
        stats.verbose = True
        stats.section("Input and debug response contracts")
    result = test_input_contract()
    stats.final_summary(1, 1 if result else 0, 0 if result else 1)
    sys.exit(0 if result else 1)

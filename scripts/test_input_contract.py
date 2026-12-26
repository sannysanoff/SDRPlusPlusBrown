#!/usr/bin/env python3
import importlib.util
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock


ROOT = Path(__file__).resolve().parent.parent
E2E_DIR = ROOT / "e2e"
sys.path.insert(0, str(E2E_DIR))
SPEC = importlib.util.spec_from_file_location("input_contract_e2e", E2E_DIR / "test_input_contract.py")
if SPEC is None or SPEC.loader is None:
    raise RuntimeError("could not load input contract test")
contract = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(contract)


class FakeContext:
    def __init__(self, temp_dir):
        self.temp_dir = temp_dir
        self.base_url = "http://debug"

    def __enter__(self):
        return self

    def __exit__(self, *args):
        return False

    def write_configs(self, cfg):
        pass

    def start(self):
        return True

    def sleep(self, seconds):
        pass

    def _print_log_tail(self, chars):
        pass


class InputContractTest(unittest.TestCase):
    def run_contract(self, overrides=None):
        responses = {
            "missing": {"error": "cannot open file"},
            "invalid": {"error": "truncated RIFF header"},
            "invalid_procfs": {"error": "truncated RIFF header"},
            "samples": {"error": "uninitialized"},
            "procfs": {"error": "procfs write failed: {'status': 'not found'}"},
        }
        if overrides:
            responses.update(overrides)

        with tempfile.TemporaryDirectory() as temp_dir:
            ctx = FakeContext(temp_dir)
            reader_path = None
            sink_active = False
            sink_replaced = False

            def module_cmd(base_url, instance_name, cmd, args="", timeout=5.0):
                nonlocal reader_path
                if instance_name == "File Source" and cmd == "set_filename":
                    if args.endswith("missing.wav"):
                        return responses["missing"]
                    if args.endswith("invalid.wav"):
                        return responses["invalid"]
                    if args.endswith("mono.wav"):
                        return {"error": "File Source requires stereo WAV"}
                    if args.endswith("pcm32.wav"):
                        return {"error": "File Source requires 8-bit or 16-bit PCM WAV"}
                    if "riff-size-" in args:
                        return {"error": "invalid RIFF size"}
                    reader_path = args
                    return {"status": "ok", "filename": reader_path}
                if instance_name == "File Source" and cmd in ("get_status", "get_filename"):
                    if cmd == "get_filename":
                        return {"filename": reader_path}
                    return {
                        "status": "ok",
                        "filename": reader_path,
                        "valid": reader_path is not None,
                        "sample_rate": 32000,
                        "channel_count": 2,
                    }
                if instance_name == "NullAudioSink" and cmd == "get_samples":
                    if sink_active:
                        return {"samples": 0}
                    if sink_replaced and "after_replacement_samples" in responses:
                        return responses["after_replacement_samples"]
                    return responses["samples"]
                if instance_name == "NullAudioSink" and cmd == "get_status":
                    if sink_active:
                        return {"status": "idle", "samples": 0, "sample_rate": 48000.0}
                    if sink_replaced and "after_replacement_status" in responses:
                        return responses["after_replacement_status"]
                    return {"status": "uninitialized"}
                raise AssertionError((instance_name, cmd, args))

            def http_get(base_url, path, timeout=5.0):
                if path == "/proc/source/filename":
                    return {"status": reader_path}
                if path == "/proc/null_audio_sink/samples":
                    if sink_active:
                        return 0
                    if sink_replaced and "after_replacement_proc_samples" in responses:
                        return responses["after_replacement_proc_samples"]
                    return {"status": "uninitialized"}
                if path == "/proc/null_audio_sink/status":
                    if sink_active:
                        return {"status": "idle"}
                    return {"status": "uninitialized"}
                if path == "/proc/null_audio_sink/sample_rate":
                    if sink_active:
                        return 48000.0
                    return {"status": "uninitialized"}
                raise AssertionError(path)

            def http_post(base_url, path, json_data=None, timeout=5.0):
                nonlocal reader_path, sink_active, sink_replaced
                if path == "/proc/source/type":
                    return {"status": "ok"}
                if path == "/proc/source/filename":
                    if responses.get("change_reader_on_invalid"):
                        reader_path = json_data
                    return responses["invalid_procfs"]
                if path == "/sink/select":
                    sink_name = json_data.get("sink") if isinstance(json_data, dict) else None
                    sink_active = sink_name == "NullAudioSink"
                    if not sink_active:
                        sink_replaced = True
                    return {"status": "ok", "sink": sink_name}
                if path == "/proc/not_registered":
                    return responses["procfs"]
                raise AssertionError((path, json_data))

            with (
                mock.patch.object(contract, "SDRPPTestContext", return_value=ctx),
                mock.patch.object(contract, "get_base_config", return_value={"moduleInstances": {}}),
                mock.patch.object(contract, "module_cmd", side_effect=module_cmd),
                mock.patch.object(contract, "http_get", side_effect=http_get),
                mock.patch.object(contract, "http_post", side_effect=http_post),
                mock.patch.object(contract, "stats"),
            ):
                return contract.test_input_contract()

    def test_expected_errors_are_accepted(self):
        self.assertTrue(self.run_contract())

    def test_unexpected_errors_are_rejected(self):
        for name in ("missing", "invalid", "invalid_procfs", "samples", "procfs"):
            with self.subTest(response=name):
                wrong = {name: {"error": "transport failure"}}
                self.assertFalse(self.run_contract(wrong))

    def test_contradictory_error_responses_are_rejected(self):
        responses = {
            "missing": {"error": "cannot open file", "status": "ok"},
            "invalid": {"error": "truncated RIFF header", "status": "ok"},
            "invalid_procfs": {"error": "truncated RIFF header", "status": "ok"},
            "procfs": {"error": "procfs write failed: {'status': 'not found'}", "status": "ok"},
        }
        for name, response in responses.items():
            with self.subTest(response=name):
                self.assertFalse(self.run_contract({name: response}))

    def test_invalid_procfs_write_must_preserve_reader_identity(self):
        self.assertFalse(self.run_contract({"change_reader_on_invalid": True}))

    def test_replaced_sink_must_not_remain_measurable(self):
        self.assertFalse(self.run_contract({
            "after_replacement_samples": {"samples": 123},
        }))


if __name__ == "__main__":
    unittest.main()

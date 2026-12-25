#!/usr/bin/env python3
import importlib.util
import io
import tempfile
import unittest
from pathlib import Path
from unittest import mock


SCRIPT = Path(__file__).with_name("capture-waterfall.py")


def load_capture():
    spec = importlib.util.spec_from_file_location("capture_waterfall_under_test", SCRIPT)
    if spec is None or spec.loader is None:
        raise RuntimeError("cannot load capture helper")
    module = importlib.util.module_from_spec(spec)
    with mock.patch("urllib.request.urlopen", side_effect=AssertionError("import started network I/O")):
        spec.loader.exec_module(module)
    return module


class FakeResponse:
    def __init__(self, body):
        self.body = body

    def __enter__(self):
        return self

    def __exit__(self, *args):
        return False

    def read(self):
        return self.body


class CaptureRequestTest(unittest.TestCase):
    def setUp(self):
        self.capture = load_capture()

    def test_procfs_write_uses_raw_body(self):
        with mock.patch.object(self.capture.urllib.request, "urlopen", return_value=FakeResponse(b"ok")) as urlopen:
            self.capture.request("/proc/source/type", "File", raw=True)
        request = urlopen.call_args.args[0]
        self.assertEqual(request.data, b"File")
        self.assertEqual(request.headers.get("Content-type"), "text/plain")

    def test_error_response_is_rejected(self):
        with mock.patch.object(
            self.capture.urllib.request, "urlopen",
            return_value=FakeResponse(b'{"error":"cannot open recording"}'),
        ):
            with self.assertRaisesRegex(RuntimeError, "cannot open recording"):
                self.capture.request("/module/File%20Source/command", {"cmd": "set_filename"})

    def test_http_error_is_rejected(self):
        error = self.capture.urllib.error.HTTPError(
            "http://debug/proc", 500, "Server Error", {}, io.BytesIO(b"boom")
        )
        with mock.patch.object(self.capture.urllib.request, "urlopen", side_effect=error):
            with self.assertRaisesRegex(RuntimeError, "HTTP 500: boom"):
                self.capture.request("/proc/source/type", "File", raw=True)


class CaptureValidationTest(unittest.TestCase):
    def setUp(self):
        self.capture = load_capture()

    def test_setup_response_must_be_ok(self):
        for response in ({}, {"status": "failed"}, {"error": "cannot open"}):
            with self.subTest(response=response):
                with self.assertRaises(RuntimeError):
                    self.capture.expect_ok(response, "set filename")
        self.capture.expect_ok({"status": "ok"}, "set filename")
        self.capture.expect_ok("ok", "source selection")

    def test_start_response_must_request_playback(self):
        with self.assertRaises(RuntimeError):
            self.capture.expect_action({"action": "other"}, "sdr_start", "start playback")
        self.capture.expect_action({"action": "sdr_start"}, "sdr_start", "start playback")

    def test_selected_filename_must_match(self):
        with self.assertRaises(RuntimeError):
            self.capture.validate_selection("File", "/wrong.wav", {"filename": "/wrong.wav"}, "/right.wav")
        self.capture.validate_selection("File", "/right.wav", {"filename": "/right.wav"}, "/right.wav")

    def test_playback_requires_fft_and_audio_progress(self):
        with self.assertRaises(RuntimeError):
            self.capture.validate_observation(10, 20, 100, 100)
        self.capture.validate_observation(10, 20, 100, 150)

    def test_boolean_sample_count_is_invalid(self):
        with mock.patch.object(self.capture, "request", return_value={"samples": True}):
            with self.assertRaisesRegex(RuntimeError, "invalid count"):
                self.capture.audio_sample_count()

    def test_file_source_status_must_confirm_real_input(self):
        response = {
            "status": "ok", "filename": "/right.wav", "valid": True,
            "running": True, "samples_read": 12,
        }
        self.assertEqual(self.capture.validate_file_source_status(response, "/right.wav"), 12)
        for invalid in (
            {}, {"status": "ok", "filename": "/right.wav", "valid": True, "running": True},
            {"status": "ok", "filename": "/wrong.wav", "valid": True, "running": True, "samples_read": 12},
            {"status": "ok", "filename": "/right.wav", "valid": False, "running": True, "samples_read": 12},
            {"status": "ok", "filename": "/right.wav", "valid": True, "running": False, "samples_read": 12},
            {"status": "ok", "filename": "/right.wav", "valid": True, "running": True, "samples_read": True},
        ):
            with self.subTest(response=invalid):
                with self.assertRaises(RuntimeError):
                    self.capture.validate_file_source_status(invalid, "/right.wav")


class FakeWav:
    def __enter__(self):
        return self

    def __exit__(self, *args):
        return False

    def getnframes(self):
        return 100

    def getframerate(self):
        return 32000

    def getnchannels(self):
        return 2

    def getsampwidth(self):
        return 2


class CaptureMainTest(unittest.TestCase):
    def setUp(self):
        self.capture = load_capture()
        self.temp = tempfile.TemporaryDirectory()
        root = Path(self.temp.name)
        self.capture.OUT = root / "captures"
        self.capture.RECORDING = root / "input.wav"
        self.capture.RECORDING.write_bytes(b"recording")

    def tearDown(self):
        self.temp.cleanup()

    def fake_request(self, path, data=None, raw=False):
        if path == "/proc/source/type":
            return "ok" if data is not None else "File"
        if path == "/proc/source/filename":
            return str(self.capture.RECORDING)
        if path == "/module/File%20Source/command":
            if data["cmd"] == "set_filename":
                return {"status": "ok", "filename": str(self.capture.RECORDING)}
            return {"filename": str(self.capture.RECORDING)}
        if path == "/sink/select":
            return {"status": "ok"}
        if path == "/sdr/start":
            return {"action": "sdr_start"}
        if path == "/sdr/status":
            return {"playing": True}
        if path == "/streams":
            return {"streams": [{"name": "Radio", "sink": "NullAudioSink", "running": True}]}
        raise AssertionError(path)

    def run_main(self, audio_samples, source_samples=(100, 200)):
        def save_png(*args, **kwargs):
            self.capture.OUT.mkdir(parents=True, exist_ok=True)
            (self.capture.OUT / "waterfall.png").write_bytes(b"\x89PNG\r\n\x1a\nimage")

        def source_status(samples):
            return {
                "status": "ok", "filename": str(self.capture.RECORDING),
                "valid": True, "running": True, "samples_read": samples,
            }

        with (
            mock.patch.object(self.capture, "request", side_effect=self.fake_request),
            mock.patch.object(self.capture, "fft_count", side_effect=[10, 20]),
            mock.patch.object(self.capture, "audio_sample_count", side_effect=audio_samples, create=True),
            mock.patch.object(self.capture, "file_source_status", side_effect=[source_status(n) for n in source_samples], create=True),
            mock.patch.object(self.capture.time, "sleep"),
            mock.patch.object(self.capture.wave, "open", return_value=FakeWav()),
            mock.patch.object(self.capture.subprocess, "run", side_effect=save_png) as run,
        ):
            self.capture.main()
        return run

    def test_missing_audio_progress_does_not_write_png(self):
        with self.assertRaisesRegex(RuntimeError, "audio input"):
            self.run_main([100, 100])
        self.assertFalse((self.capture.OUT / "waterfall.png").exists())

    def test_missing_file_source_progress_does_not_write_png(self):
        with self.assertRaisesRegex(RuntimeError, "File Source input"):
            self.run_main([100, 200], source_samples=(100, 100))
        self.assertFalse((self.capture.OUT / "waterfall.png").exists())


class CaptureImportTest(unittest.TestCase):
    def test_import_does_not_start_capture(self):
        module = load_capture()
        self.assertTrue(callable(module.main))


if __name__ == "__main__":
    unittest.main()

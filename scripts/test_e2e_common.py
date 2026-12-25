#!/usr/bin/env python3
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock


sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "e2e"))
import e2e_common


class FakeResponse:
    def __enter__(self):
        return self

    def __exit__(self, *args):
        return False

    def read(self):
        return b"ok"


class E2EContractTest(unittest.TestCase):
    def test_procfs_scalar_uses_raw_body(self):
        with mock.patch.object(e2e_common.urllib.request, "urlopen", return_value=FakeResponse()) as urlopen:
            e2e_common.http_post("http://debug", "/proc/source/type", "File")
        request = urlopen.call_args.args[0]
        self.assertEqual(request.data, b"File")
        self.assertEqual(request.headers.get("Content-type"), "text/plain")

    def test_json_command_body_unchanged(self):
        with mock.patch.object(e2e_common.urllib.request, "urlopen", return_value=FakeResponse()) as urlopen:
            e2e_common.http_post(
                "http://debug", "/module/File%20Source/command", {"cmd": "get_filename"}
            )
        request = urlopen.call_args.args[0]
        self.assertEqual(request.data, b'{"cmd": "get_filename"}')
        self.assertEqual(request.headers.get("Content-type"), "application/json")

    def test_skip_is_not_a_failure(self):
        completed = SimpleNamespace(
            returncode=0,
            stdout="TEST_RESULT|audio_case|SKIP|no audio device\nSUMMARY|total=1|passed=0|failed=0|skipped=1\n",
            stderr="",
        )
        with mock.patch.object(e2e_common.subprocess, "run", return_value=completed):
            result = e2e_common.run_single_test_file(Path("audio_case.py"))
        self.assertEqual(result["failed"], 0)
        self.assertEqual(result["skipped"], 1)

    def test_reduced_default_excludes_unbuilt_modules(self):
        unsupported = {
            "test_dabplus_decoder.py",
            "test_radiosonde_decoder.py",
            "test_recorder_timezone.py",
            "test_frequency_manager_modes.py",
        }
        self.assertTrue(unsupported.isdisjoint(e2e_common.REDUCED_BUILD_TESTS))


if __name__ == "__main__":
    unittest.main()

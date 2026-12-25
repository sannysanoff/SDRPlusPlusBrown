#!/usr/bin/env python3
import sys
import unittest
import io
import urllib.error
from email.message import Message
from pathlib import Path
from types import SimpleNamespace
from unittest import mock


sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "e2e"))
import e2e_common


class FakeResponse:
    def __init__(self, body=b"ok"):
        self.body = body

    def __enter__(self):
        return self

    def __exit__(self, *args):
        return False

    def read(self):
        return self.body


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

    def test_nonzero_exit_after_pass_is_a_failure(self):
        completed = SimpleNamespace(
            returncode=7,
            stdout="TEST_RESULT|completed_case|PASS|ok\n",
            stderr="crash after partial results\n",
        )
        with mock.patch.object(e2e_common.subprocess, "run", return_value=completed):
            result = e2e_common.run_single_test_file(Path("partial_case.py"))
        self.assertEqual(result["passed"], 1)
        self.assertEqual(result["failed"], 1)
        self.assertEqual(result["tests"][-1]["status"], "FAIL")
        self.assertEqual(result["tests"][-1]["exit_code"], 7)

    def test_missing_summary_fails_unfinished_cases(self):
        completed = SimpleNamespace(
            returncode=0,
            stdout="TEST_RESULT|completed_case|PASS|ok\n",
            stderr="",
        )
        with mock.patch.object(e2e_common.subprocess, "run", return_value=completed):
            result = e2e_common.run_single_test_file(Path("unfinished_case.py"))
        self.assertEqual(result["passed"], 1)
        self.assertEqual(result["failed"], 1)
        self.assertEqual(result["tests"][-1]["name"], "unfinished")
        self.assertEqual(result["tests"][-1]["status"], "FAIL")

    def test_summary_count_mismatch_fails_unfinished_case(self):
        completed = SimpleNamespace(
            returncode=0,
            stdout="TEST_RESULT|completed_case|PASS|ok\nSUMMARY|total=2|passed=1|failed=0\n",
            stderr="",
        )
        with mock.patch.object(e2e_common.subprocess, "run", return_value=completed):
            result = e2e_common.run_single_test_file(Path("inconsistent_case.py"))
        self.assertEqual(result["passed"], 1)
        self.assertEqual(result["failed"], 1)
        self.assertEqual(result["tests"][-1]["name"], "summary mismatch")
        self.assertEqual(result["tests"][-1]["status"], "FAIL")

    def test_empty_successful_output_is_a_failure(self):
        completed = SimpleNamespace(returncode=0, stdout="", stderr="")
        with mock.patch.object(e2e_common.subprocess, "run", return_value=completed):
            result = e2e_common.run_single_test_file(Path("empty_case.py"))
        self.assertEqual(result["passed"], 0)
        self.assertEqual(result["failed"], 1)
        self.assertEqual(result["tests"][-1]["status"], "FAIL")

    def test_zero_result_summary_must_be_consistent(self):
        summaries = (
            "SUMMARY|total=0|passed=0|failed=1|skipped=1\n",
            "SUMMARY|total=0|passed=1|failed=0|skipped=0\n",
            "SUMMARY|total=0|passed=0|failed=0|skipped=1\n",
        )
        for summary in summaries:
            with self.subTest(summary=summary):
                completed = SimpleNamespace(returncode=0, stdout=summary, stderr="")
                with mock.patch.object(e2e_common.subprocess, "run", return_value=completed):
                    result = e2e_common.run_single_test_file(Path("zero_result_case.py"))
                self.assertEqual(result["passed"], 0)
                self.assertEqual(result["failed"], 1)
                self.assertEqual(result["total"], 1)
                self.assertEqual(result["tests"][-1]["name"], "no tests")
                self.assertEqual(result["tests"][-1]["status"], "FAIL")

    def test_consistent_zero_test_summary_is_synthetic_failure(self):
        completed = SimpleNamespace(
            returncode=0,
            stdout="SUMMARY|total=0|passed=0|failed=0|skipped=0\n",
            stderr="",
        )
        with mock.patch.object(e2e_common.subprocess, "run", return_value=completed):
            result = e2e_common.run_single_test_file(Path("zero_tests_case.py"))
        self.assertEqual(result["total"], 1)
        self.assertEqual(result["passed"], 0)
        self.assertEqual(result["failed"], 1)
        self.assertEqual(result["skipped"], 0)
        self.assertEqual(result["tests"], [{
            "name": "no tests",
            "status": "FAIL",
            "message": "child completed without any test results",
        }])

    def test_ordinary_failure_exit_is_not_counted_twice(self):
        completed = SimpleNamespace(
            returncode=1,
            stdout="TEST_START|case\nTEST_RESULT|case|FAIL|bad\nSUMMARY|total=1|passed=0|failed=1\n",
            stderr="",
        )
        with mock.patch.object(e2e_common.subprocess, "run", return_value=completed):
            result = e2e_common.run_single_test_file(Path("ordinary_failure.py"))
        self.assertEqual(result["total"], 1)
        self.assertEqual(result["failed"], 1)
        self.assertEqual(len(result["tests"]), 1)

    def test_trailing_test_start_without_result_is_a_failure(self):
        completed = SimpleNamespace(
            returncode=0,
            stdout=(
                "TEST_START|completed\nTEST_RESULT|completed|PASS|ok\n"
                "TEST_START|unfinished\nSUMMARY|total=1|passed=1|failed=0\n"
            ),
            stderr="",
        )
        with mock.patch.object(e2e_common.subprocess, "run", return_value=completed):
            result = e2e_common.run_single_test_file(Path("trailing_start.py"))
        self.assertEqual(result["total"], 2)
        self.assertEqual(result["passed"], 1)
        self.assertEqual(result["failed"], 1)
        self.assertEqual(result["tests"][-1]["name"], "unfinished")

    def test_repeated_test_name_cannot_hide_an_unfinished_start(self):
        completed = SimpleNamespace(
            returncode=0,
            stdout=(
                "TEST_START|case\nTEST_RESULT|case|PASS|ok\n"
                "TEST_START|case\nSUMMARY|total=1|passed=1|failed=0\n"
            ),
            stderr="",
        )
        with mock.patch.object(e2e_common.subprocess, "run", return_value=completed):
            result = e2e_common.run_single_test_file(Path("repeated_name.py"))
        self.assertEqual(result["total"], 2)
        self.assertEqual(result["passed"], 1)
        self.assertEqual(result["failed"], 1)
        self.assertEqual(result["tests"][-1]["name"], "case")
        self.assertEqual(result["tests"][-1]["message"], "test started without a final result")

    def test_suite_start_with_child_results_is_not_unfinished(self):
        completed = SimpleNamespace(
            returncode=0,
            stdout="TEST_START|suite\nTEST_RESULT|child|PASS|ok\nSUMMARY|total=1|passed=1|failed=0\n",
            stderr="",
        )
        with mock.patch.object(e2e_common.subprocess, "run", return_value=completed):
            result = e2e_common.run_single_test_file(Path("suite.py"))
        self.assertEqual(result["failed"], 0)
        self.assertEqual(result["passed"], 1)

    def test_reported_failure_without_summary_is_not_counted_twice(self):
        completed = SimpleNamespace(
            returncode=1,
            stdout="TEST_RESULT|case|FAIL|bad\n",
            stderr="",
        )
        with mock.patch.object(e2e_common.subprocess, "run", return_value=completed):
            result = e2e_common.run_single_test_file(Path("reported_failure.py"))
        self.assertEqual(result["total"], 1)
        self.assertEqual(result["failed"], 1)
        self.assertEqual(len(result["tests"]), 1)

    def test_verbose_prefix_does_not_hide_first_result(self):
        completed = SimpleNamespace(
            returncode=0,
            stdout=(
                "TEST_START|suite\n"
                "[suite] TEST_RESULT|first|PASS|ok\n"
                "TEST_RESULT|second|PASS|ok\n"
                "SUMMARY|total=2|passed=2|failed=0\n"
            ),
            stderr="",
        )
        with mock.patch.object(e2e_common.subprocess, "run", return_value=completed):
            result = e2e_common.run_single_test_file(Path("suite.py"))
        self.assertEqual(result["total"], 2)
        self.assertEqual(result["passed"], 2)
        self.assertEqual(result["failed"], 0)

    def test_non_object_procfs_json_is_a_write_error(self):
        for body in (b"null", b"1", b"[]"):
            with self.subTest(body=body):
                with mock.patch.object(e2e_common.urllib.request, "urlopen", return_value=FakeResponse(body)):
                    response = e2e_common.http_post("http://debug", "/proc/source/type", "File")
                self.assertIsInstance(response, dict)
                self.assertIn("error", response)

    def test_http_error_bodies_are_parsed_and_propagated(self):
        cases = (
            (
                lambda: e2e_common.http_get("http://debug", "/module/File%20Source/command"),
                b'{"error":"invalid WAV"}',
                {"error": "invalid WAV"},
            ),
            (
                lambda: e2e_common.http_post("http://debug", "/module/File%20Source/command", {}),
                b'{"error":"invalid WAV"}',
                {"error": "invalid WAV"},
            ),
            (
                lambda: e2e_common.http_get("http://debug", "/missing"),
                b"not found",
                {"error": "HTTP 500: not found"},
            ),
            (
                lambda: e2e_common.http_post("http://debug", "/module/Test/command", {}),
                b"not found",
                {"error": "HTTP 500: not found"},
            ),
            (
                lambda: e2e_common.http_post("http://debug", "/proc/source/filename", "bad.wav"),
                b"invalid WAV",
                {"error": "procfs write failed: {'status': 'invalid WAV'}"},
            ),
        )
        for request, body, expected in cases:
            with self.subTest(path=request):
                error = urllib.error.HTTPError(
                    "http://debug", 500, "Internal Server Error", Message(), io.BytesIO(body)
                )
                with mock.patch.object(e2e_common.urllib.request, "urlopen", side_effect=error):
                    self.assertEqual(request(), expected)

    def test_procfs_plain_text_errors_are_not_success(self):
        for body in (b"not found", b"operation not supported", b""):
            with self.subTest(body=body):
                response = e2e_common.parse_response(body)
                ok, _ = e2e_common.assert_response_ok(response, "procfs write", require_status=True)
                self.assertFalse(ok)
        self.assertEqual(e2e_common.parse_response(b"ok"), {"status": "ok"})
        self.assertTrue(e2e_common.assert_response_ok({"status": "active"}, require_status=False)[0])

    def test_sample_counter_requires_a_valid_measurement(self):
        parse = getattr(e2e_common, "parse_sample_count", None)
        if parse is None:
            self.fail("sample counter parser is missing")
        self.assertEqual(parse({"samples": 12}), 12)
        for response in ({}, {"error": " unavailable"}, {"samples": None}, {"samples": True}, {"samples": -1}, {"samples": 1.5}):
            with self.subTest(response=response):
                with self.assertRaises(ValueError):
                    parse(response)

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

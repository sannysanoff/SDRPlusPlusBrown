#!/usr/bin/env python3
import io
import json
import os
import runpy
import unittest
from pathlib import Path
from unittest.mock import patch

PROBE = Path(__file__).with_name("sdrpp-readiness.py")
FLAGS = ("ready", "httpListening", "mainLoopStarted")


class ReadinessProbeTest(unittest.TestCase):
    def setUp(self):
        self.env = patch.dict(os.environ, {"SDRPP_HTTP_PORT": "8085"})
        self.env.start()
        self.addCleanup(self.env.stop)

    def run_probe(self, *statuses):
        responses = [io.BytesIO(json.dumps(status).encode()) for status in statuses]
        with patch("urllib.request.urlopen", side_effect=responses) as request:
            codes = []
            for _ in statuses:
                with self.assertRaises(SystemExit) as raised:
                    runpy.run_path(str(PROBE), run_name="__main__")
                codes.append(raised.exception.code)
        return codes, request

    def test_all_flags_true_is_ready(self):
        codes, request = self.run_probe(dict.fromkeys(FLAGS, True))
        self.assertEqual(codes, [0])
        request.assert_called_once_with("http://localhost:8085/status", timeout=2)

    def test_each_flag_is_required(self):
        for flag in FLAGS:
            with self.subTest(flag=flag):
                status = dict.fromkeys(FLAGS, True)
                status[flag] = False
                codes, _ = self.run_probe(status)
                self.assertEqual(codes, [1])

    def test_each_invocation_fetches_fresh_status(self):
        ready = dict.fromkeys(FLAGS, True)
        not_ready = dict(ready, httpListening=False)
        codes, request = self.run_probe(ready, not_ready)
        self.assertEqual(codes, [0, 1])
        self.assertEqual(request.call_count, 2)

    def test_malformed_status_is_not_ready(self):
        codes, _ = self.run_probe(["ready"])
        self.assertEqual(codes, [1])


if __name__ == "__main__":
    unittest.main()

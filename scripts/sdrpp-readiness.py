#!/usr/bin/env python3
import json
import os
import urllib.request

status = json.load(urllib.request.urlopen(
    "http://localhost:" + os.environ["SDRPP_HTTP_PORT"] + "/status", timeout=2))
flags = ("ready", "httpListening", "mainLoopStarted")
raise SystemExit(0 if isinstance(status, dict) and all(status.get(flag) is True for flag in flags) else 1)

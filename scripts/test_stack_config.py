#!/usr/bin/env python3
import json
import shutil
import subprocess
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parent.parent
COMPOSE = ROOT / "docker" / "sdrpp-compose.yaml"


class StackContractTest(unittest.TestCase):
    def compose_config(self):
        if shutil.which("docker") is None:
            self.skipTest("docker is unavailable")
        output = subprocess.check_output(
            ["docker", "compose", "--profile", "e2e", "-f", str(COMPOSE), "config", "--format", "json"],
            text=True,
        )
        return json.loads(output)

    def test_runtime_and_e2e_have_isolated_read_only_artifacts(self):
        config = self.compose_config()
        services = config["services"]
        runtime = next(v for v in services["sdrpp"]["volumes"] if v["target"] == "/src/build")
        e2e = next(v for v in services["e2e"]["volumes"] if v["target"] == "/src/build")
        self.assertEqual(runtime["source"], "sdrpp-runtime")
        self.assertEqual(e2e["source"], "sdrpp-e2e")
        self.assertNotEqual(runtime["source"], e2e["source"])
        self.assertTrue(runtime.get("read_only"))
        self.assertTrue(e2e.get("read_only"))
        runtime_build_mounts = {v["source"]: v["target"] for v in services["build"]["volumes"]}
        e2e_build_mounts = {v["source"]: v["target"] for v in services["build-e2e"]["volumes"]}
        self.assertEqual(runtime_build_mounts.get("sdrpp-runtime"), "/artifacts/runtime")
        self.assertEqual(e2e_build_mounts.get("sdrpp-e2e"), "/artifacts/e2e")
        self.assertIn("sdrpp-build-runtime", runtime_build_mounts)
        self.assertIn("sdrpp-build-e2e", e2e_build_mounts)
        self.assertEqual(runtime_build_mounts.get("sdrpp-build-lock"), "/var/lock")
        self.assertEqual(e2e_build_mounts.get("sdrpp-build-lock"), "/var/lock")

    def test_healthcheck_uses_shared_readiness_probe(self):
        healthcheck = self.compose_config()["services"]["sdrpp"]["healthcheck"]
        self.assertEqual(
            healthcheck["test"],
            ["CMD", "python3", "/src/scripts/sdrpp-readiness.py"],
        )
        self.assertTrue((ROOT / "scripts" / "sdrpp-readiness.py").is_file())

    def test_build_is_locked_and_removes_stale_outputs(self):
        script = (ROOT / "scripts" / "build-sdrpp.sh").read_text()
        self.assertIn("flock", script)
        self.assertLess(script.index('rm -rf "$BUILD_ROOT/build"'), script.index("cmake -S /src"))

    def test_failed_build_cannot_leave_stale_artifacts(self):
        script = (ROOT / "scripts" / "build-sdrpp.sh").read_text()
        clean = 'find "$artifact" -mindepth 1 -maxdepth 1 -exec rm -rf {} +'
        self.assertEqual(script.count(clean), 1)
        self.assertLess(script.index(clean), script.index("cmake -S /src"))
        self.assertGreater(script.index('cp -a "$BUILD_ROOT/build/." "$artifact/"'), script.index("cmake --install"))

    def test_compiled_prefix_matches_runtime_and_install_uses_work_prefix(self):
        script = (ROOT / "scripts" / "build-sdrpp.sh").read_text()
        self.assertIn("-DCMAKE_INSTALL_PREFIX=/src/build/root_dev/inst", script)
        self.assertIn(
            'cmake --install "$BUILD_ROOT/build" --prefix "$BUILD_ROOT/build/root_dev/inst"',
            script,
        )

    def test_headless_docs_do_not_advertise_an_unsupported_full_build_option(self):
        docs = (ROOT / "docker" / "SDRPP-HEADLESS.md").read_text()
        self.assertNotIn("--all", docs)
        self.assertIn("sdrpp-infra", docs)
        self.assertIn("scripts/sdrpp-stack.sh", docs)
        self.assertIn("branch", docs)


if __name__ == "__main__":
    unittest.main()

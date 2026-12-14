"""Portable replay unit checks."""
import importlib.util
import io
import json
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path, PurePosixPath
from unittest.mock import patch

spec = importlib.util.spec_from_file_location(
    "replay", Path(__file__).with_name("replay-parallel-backend-variants.py"))
replay = importlib.util.module_from_spec(spec)
spec.loader.exec_module(replay)


class ReplayTests(unittest.TestCase):
    headers = (f"--- a/{replay.SOURCE}\n+++ b/{replay.SOURCE}\n").encode()
    wrapped_timeout = """118: CMake Error at /src/test/execution/parallel_backend_child.cmake:58 (message):
118:   ordinary-allocations: child failed (status Process terminated due to
118:   timeout)
118:
 3/56 Test #118: execution_i1a_01_ordinary-allocations ...............***Failed   30.04 sec
"""

    def test_hunks_exact_and_at_stated_offsets(self):
        patch = self.headers + b"@@ -2,2 +2,2 @@\n same\n-old\n+new\n"
        self.assertEqual(replay.apply_diff(b"head\nsame\nold\n", patch), b"head\nsame\nnew\n")
        for bad in (b"extra\nhead\nsame\nold\n", b"head\nsame \nold\n", b"head\nsame\r\nold\r\n"):
            with self.assertRaises(ValueError):
                replay.apply_diff(bad, patch)
        for bad in (patch.replace(b"+2,2", b"+1,2"), patch + b"junk\n", patch[:-5]):
            with self.assertRaises(ValueError):
                replay.apply_diff(b"head\nsame\nold\n", bad)

    def test_insert_delete_and_missing_newline(self):
        marker = replay.NO_NEWLINE
        patch = self.headers + b"@@ -0,0 +1 @@\n+new\n" + marker
        self.assertEqual(replay.apply_diff(b"", patch), b"new")
        patch = self.headers + b"@@ -1 +0,0 @@\n-old\n" + marker
        self.assertEqual(replay.apply_diff(b"old", patch), b"")

    def test_prepare_enforces_the_recorded_hashes(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            variants, prepared = root / "variants", root / "prepared"
            (variants / "input").mkdir(parents=True)
            (variants / "input/default_pool.orig.cpp").write_bytes(b"old\n")
            diff = variants / "V01.patch"
            diff.write_bytes(self.headers + b"@@ -1 +1 @@\n-old\n+new\n")
            manifest = variants / "manifest.json"
            original_hash = replay.sha(b"old\n")
            replay.write_json(manifest, {"schema": 1, "source": replay.SOURCE, "original_sha256": original_hash,
                                         "variants": {"V00": original_hash, "V01": replay.sha(b"new\n")}})
            recorded = manifest.read_bytes()
            with patch.object(replay, "VARIANTS", variants), patch.object(replay, "PREPARED", prepared):
                with redirect_stdout(io.StringIO()):
                    replay.prepare()
                self.assertEqual((prepared / "V01.cpp").read_bytes(), b"new\n")
                diff.write_bytes(diff.read_bytes().replace(b"+new", b"+changed"))
                with self.assertRaisesRegex(ValueError, "patched variants do not match manifest"):
                    replay.prepare()
            self.assertEqual(manifest.read_bytes(), recorded)
            self.assertEqual((prepared / "V01.cpp").read_bytes(), b"new\n")

    def test_console_preserves_diagnostics_across_parallel_rows(self):
        log = """25: WARNING: ThreadSanitizer: data race (pid=27)
26: C:/test/pool.cpp(41): Failure
25: unrelated.cpp:25: call
2/5 Test #26: assertion ...........Subprocess aborted***Exception:   0.02 sec
1/5 Test #25: race ................***Failed    0.03 sec
3/5 Test #27: trap ................***Exception: Illegal  0.02 sec
28: child failed (status Process terminated due to timeout)
4/5 Test #28: timeout .............***Failed  30.03 sec
5/5 Test #29: skipped .............***Skipped  0.00 sec
"""
        expected = ["sanitizer", "assertion", "trap", "timeout", "not_run"]
        rows = replay.ctest_results(log, None, ["race", "assertion", "trap", "timeout", "skipped"])
        self.assertEqual([row["classification"] for row in rows.values()], expected)
        self.assertEqual(rows["race"]["sanitizer"], "TSan")
        self.assertTrue(rows["skipped"]["skipped"])

    def test_junit_sanitizer_reports_and_passing_control(self):
        xml = """<testsuite>
          <testcase name="asan" status="fail"><failure message="Failed"/>
            <system-out>ERROR: AddressSanitizer: heap-use-after-free</system-out></testcase>
          <testcase name="ubsan" status="fail"><failure message="Failed"/>
            <system-out>source.cpp:4:1: runtime error: signed integer overflow</system-out></testcase>
          <testcase name="lsan_control" status="run">
            <system-out>ERROR: LeakSanitizer: detected memory leaks</system-out></testcase>
          <testcase name="lsan_bad" status="fail"><failure message="Failed"/>
            <system-out>ERROR: LeakSanitizer: detected memory leaks</system-out></testcase>
          <testcase name="win_crash" status="fail"><failure message="Failed"/>
            <system-out>child failed (status 0xc0000005)</system-out></testcase>
          <testcase name="win_trap" status="fail"><failure message="Failed"/>
            <system-out>child failed (status -1073741795)</system-out></testcase>
          <testcase name="not_run" status="notrun"><skipped/></testcase>
        </testsuite>"""
        with tempfile.TemporaryDirectory() as tmp:
            report = Path(tmp) / "report.xml"
            report.write_text(xml, encoding="utf-8")
            names = ["asan", "ubsan", "lsan_control", "lsan_bad", "win_crash", "win_trap", "not_run"]
            rows = replay.ctest_results("", report, names)
        self.assertEqual([row["classification"] for row in rows.values()],
                         ["sanitizer", "sanitizer", "passed", "sanitizer", "crash", "trap", "not_run"])
        for name, kind in [("lsan_bad", "LSan"), ("asan", "ASan"), ("ubsan", "UBSan")]:
            self.assertEqual(rows[name]["sanitizer"], kind)

    def test_wrapped_child_status(self):
        name = "execution_i1a_01_ordinary-allocations"
        rows = replay.ctest_results(self.wrapped_timeout, None, [name])
        self.assertEqual(rows[name], {"classification": "timeout",
                                      "detail": "***Failed Process terminated due to timeout"})

    def test_reclassify_saved_runs(self):
        name = "execution_i1a_01_ordinary-allocations"
        other = "another_row"
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            outputs = [root / "console", root / "junit"]
            for output in outputs:
                state = {"identity": {"source": "/not/here"}, "tests": [name, other], "variants": {
                    "V10": {"build": "built", "build_exit": 0, "ctest_exit": 8, "rows": {
                        name: {"classification": "crash"}, other: {"classification": "not_run"}}},
                    "V11": {"build": "build_failed", "build_exit": 1, "rows": {}}}}
                replay.write_json(output / "results.json", state)
                command = ["ctest", "-V"]
                if output.name == "junit":
                    report = output / "V10-ctest.xml"
                    # The recorded run's absolute path need not exist after a transfer.
                    command += ["--output-junit", "/other/host/V10-ctest.xml"]
                    report.write_text(f'<testsuite><testcase name="{other}" status="run"/></testsuite>',
                                      encoding="utf-8")
                (output / "V10-ctest.log").write_text(json.dumps(command) + "\n" + self.wrapped_timeout,
                                                      encoding="utf-8")
                (output / "matrix.md").write_text("old matrix\n", encoding="utf-8")

            stdout = io.StringIO()
            argv = ["replay", "reclassify", *map(str, outputs)]
            with patch.object(sys, "argv", argv), patch.object(replay, "child_command") as child:
                with redirect_stdout(stdout):
                    self.assertEqual(replay.main(), 0)
                child.assert_not_called()
            self.assertEqual(stdout.getvalue().splitlines(), [
                f"{outputs[0]}: V10 {name}: crash -> timeout",
                f"{outputs[1]}: V10 {name}: crash -> timeout",
                f"{outputs[1]}: V10 {other}: not_run -> passed",
            ])
            for output in outputs:
                state = json.loads((output / "results.json").read_text(encoding="utf-8"))
                self.assertEqual(state["identity"], {"source": "/not/here"})
                self.assertEqual(state["variants"]["V11"], {"build": "build_failed", "build_exit": 1, "rows": {}})
                self.assertEqual(state["variants"]["V10"]["ctest_exit"], 8)
                self.assertEqual(state["variants"]["V10"]["rows"][name]["classification"], "timeout")
                self.assertIn("| V10 | built | timeout |", (output / "matrix.md").read_text(encoding="utf-8"))
            with redirect_stdout(io.StringIO()) as unchanged:
                self.assertEqual(replay.reclassify(outputs), 0)
            self.assertEqual(unchanged.getvalue(), "")

    def test_mapping_and_restore_after_interrupt(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve()
            source = root / "test.cpp"
            source.write_bytes(b"original")
            mounts = [(root, PurePosixPath("/src"))]
            self.assertEqual(replay.mapped(source, mounts), "/src/test.cpp")
            with self.assertRaises(KeyboardInterrupt):
                with replay.installed(source, b"variant", b"original", replay.sha(b"original")):
                    self.assertEqual(source.read_bytes(), b"variant")
                    raise KeyboardInterrupt()
            self.assertEqual(source.read_bytes(), b"original")
            with self.assertRaises(ValueError):
                with replay.installed(source, b"variant", b"other", replay.sha(b"other")):
                    self.fail("the unrecognized source should not have been touched")
            self.assertEqual(source.read_bytes(), b"original")


if __name__ == "__main__":
    unittest.main()

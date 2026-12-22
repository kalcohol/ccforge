"""Exercise the Linux driver with local Git fixtures and stand-in lanes."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


LANE = r"""#!/usr/bin/env bash
set -eu
echo private-lane-output
dir=${FORGE_TIMING_FILE%/*}
lane=${dir##*/}
[[ "$dir/source" == "$PWD" && "${FORGE_TIMING_FILE##*/}" == timing.tsv ]]
[[ "$(git rev-parse HEAD)" == "$REV" ]]
[[ "$(git -C 3rdparty/googletest rev-parse HEAD)" == "$(git rev-parse HEAD:3rdparty/googletest)" ]]
echo "$lane ${0##*/} $*" >> "$EVENTS"
if [[ -n "${PAIR:-}" ]]; then
    [[ "$FORGE_BUILD_JOBS $FORGE_FIXTURE_JOBS $FORGE_PROBE_JOBS $FORGE_PREBUILD_PROBES" == "4 2 3 1" ]]
    touch "$EVENTS.$lane"
    for i in {1..300}; do
        [[ -f "$EVENTS.llvm" && -f "$EVENTS.gcc16" ]] && break
        sleep 0.02
    done
    [[ -f "$EVENTS.llvm" && -f "$EVENTS.gcc16" ]]
    if [[ "$lane" == llvm ]]; then exit 9; fi
    sleep 0.5
    echo "finished $lane" >> "$EVENTS"
fi
"""


class ZigBudgetTests(unittest.TestCase):
    def test_build_and_nested_jobs(self):
        helper = Path(__file__).with_name("lib") / "verification-run.sh"
        commands = r"""
            set -euo pipefail
            source "$1"
            show_level() { printf '%s ' "${CMAKE_BUILD_PARALLEL_LEVEL:-unset}"; }
            FORGE_BUILD_JOBS=16 FORGE_PROBE_JOBS=12 FORGE_FIXTURE_JOBS=10
            forge_zig_job_budget 2048 128
            echo "$FORGE_BUILD_JOBS $FORGE_PROBE_JOBS $FORGE_FIXTURE_JOBS"
            for phase in configure build test fixtures; do
                forge_timed zig "$phase" show_level
            done
            FORGE_BUILD_JOBS=3 FORGE_FIXTURE_JOBS=2
            forge_zig_job_budget 2048 32
            forge_timed zig test show_level
            forge_timed zig fixtures show_level
            forge_zig_job_budget max 32
            forge_timed zig test show_level
            show_level
        """
        levels = subprocess.check_output(["bash", "-c", commands, "budget", str(helper)],
                                         env={"PATH": os.environ["PATH"]}, text=True)
        self.assertEqual(levels.split(), "7 7 7 unset 7 7 1 3 1 unset unset".split())


class NativeGccTests(unittest.TestCase):
    def test_execution_modes(self):
        # Capture the two real runner invocations at the container boundary.
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            scripts = root / "scripts"
            original = Path(__file__).resolve().parent
            shutil.copytree(original / "lib", scripts / "lib")
            runner = shutil.copy(original / "verify-native.sh", scripts)
            podman = root / "podman"
            podman.write_text(r"""#!/usr/bin/env bash
set -eu
case "$1" in
    build)
        [[ "$2" == --iidfile ]]
        printf '%064d' 1 > "$3" ;;
    run)
        while [[ "$1" != build/gcc-exec* ]]; do shift; done
        printf '%s\n' "$@" > "$1.args" ;;
    *) exit 2 ;;
esac
""")
            podman.chmod(0o755)
            subprocess.run([runner, "gcc-exec23", "gcc-exec"], check=True, timeout=10,
                           env={"PATH": os.environ["PATH"], "PODMAN": str(podman)},
                           stdout=subprocess.DEVNULL)
            args23, args26 = [(root / "build" / (key + ".args")).read_text().splitlines()
                              for key in ("gcc-exec23", "gcc-exec")]
            self.assertEqual(args23[:2], ["build/gcc-exec23", "23"])
            self.assertEqual(args26[:2], ["build/gcc-exec", "26"])
            args23.remove("-DCMAKE_CXX_FLAGS_DEBUG=-O2 -UNDEBUG")
            self.assertEqual(args23[2:], args26[2:])
            for group in ("EXECUTION", "FORGE", "FORGE_RUNTIME", "FORGE_RESOURCE",
                          "FORGE_IO", "FORGE_ERASURE"):
                self.assertIn(f"-DFORGE_TEST_ENABLE_{group}=ON", args23)
            self.assertIn("-DFORGE_TEST_REQUIRE_NATIVE_POLICIES=ON", args23)


class LinuxDriverTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        base = Path(tmp.name).resolve()
        self.root, gtest = base / "source repo", base / "gtest"
        self.events = base / "events"
        self.env = dict(PATH=os.environ["PATH"], HOME=str(base), GIT_CONFIG_NOSYSTEM="1",
                        GIT_ALLOW_PROTOCOL="file", EVENTS=str(self.events))

        def git(repo, *args):
            return subprocess.check_output(["git", "-c", "user.name=Fixture",
                                            "-c", "user.email=test@example.org", *args],
                                           cwd=repo, env=self.env, text=True).strip()

        for repo in (self.root, gtest):
            repo.mkdir()
            git(repo, "init", "-q")
        git(gtest, "commit", "--allow-empty", "-qm", "base")
        (gtest / "CMakeLists.txt").touch()
        git(gtest, "add", "CMakeLists.txt")
        git(gtest, "commit", "-qm", "fixture")
        git(self.root, "submodule", "add", "-q", "--depth", "1", gtest.as_uri(), "3rdparty/googletest")
        self.assertEqual(git(self.root / "3rdparty/googletest", "rev-parse", "--is-shallow-repository"), "true")
        (self.root / ".gitignore").write_text("/build/\n")
        scripts = self.root / "scripts"
        scripts.mkdir()
        shutil.copy(Path(__file__).with_name("verify-linux.py"), scripts)
        for script in ("verify-native.sh", "verify-standard-only.sh"):
            (scripts / script).write_text(LANE)
            (scripts / script).chmod(0o755)
        git(self.root, "add", ".")
        git(self.root, "commit", "-qm", "fixture")
        self.env["REV"] = git(self.root, "rev-parse", "HEAD")

    def invoke(self, *args):
        result = subprocess.run([sys.executable, "scripts/verify-linux.py", *args],
                                cwd=self.root, env=self.env, text=True, timeout=30,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.assertNotIn("private-lane-output", result.stdout)
        return result.returncode

    def test_default_matrix(self):
        self.assertEqual(self.invoke(), 0)
        self.assertEqual(self.events.read_text().splitlines(),
                         [f"{x} verify-native.sh {x}" for x in "llvm gcc16 gcc-exec gcc-exec23 zig asan tsan".split()]
                         + ["std verify-standard-only.sh llvm"])
        self.assertFalse(list(self.root.glob("build/review/linux-*/*/source")))

    def test_kept_copy_and_receipt(self):
        self.env.update(GIT_DIR=str(self.root / ".git"), GIT_WORK_TREE=str(self.root))
        self.assertEqual(self.invoke("--lanes", "std", "--keep"), 0)
        run, = self.root.glob("build/review/linux-*")
        self.assertTrue((run / "std/source/3rdparty/googletest/CMakeLists.txt").is_file())
        header, result = (run / "summary.tsv").read_text().splitlines()
        row = dict(zip(header.split("\t"), result.split("\t")))
        self.assertEqual((row["head"], row["lane"], row["rc"]), (self.env["REV"], "std", "0"))
        self.assertGreaterEqual(int(row["elapsed_ms"]), 0)

    def test_failure_drains_active_lane_and_stops_dispatch(self):
        self.env["PAIR"] = "1"
        self.assertEqual(self.invoke("--lanes", "llvm", "gcc16", "zig", "--workers", "2",
                                     "--build-jobs", "4", "--fixture-jobs", "2",
                                     "--probe-jobs", "3", "--prebuild-probes"), 9)
        self.assertCountEqual(self.events.read_text().splitlines(),
                              ["llvm verify-native.sh llvm", "gcc16 verify-native.sh gcc16", "finished gcc16"])
        copies = self.root.glob("build/review/linux-*/*/source")
        self.assertCountEqual([p.parent.name for p in copies], ["llvm", "gcc16"])

    def test_dirty_source_or_submodule_stops_before_dispatch(self):
        for repo in (self.root, self.root / "3rdparty/googletest"):
            (repo / "dirty").touch()
            self.assertNotEqual(self.invoke("--lanes", "llvm"), 0)
            self.assertFalse(self.events.exists())
            (repo / "dirty").unlink()


if __name__ == "__main__":
    unittest.main()

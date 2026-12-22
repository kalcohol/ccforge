#!/usr/bin/env python3
"""Run Linux verification lanes in independent local clones of one clean commit."""

import argparse
from concurrent.futures import FIRST_COMPLETED, ThreadPoolExecutor, wait
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile
import time


ROOT = Path(__file__).resolve().parents[1]
GTEST = Path("3rdparty/googletest")
LANES = ("llvm", "gcc16", "gcc-exec", "gcc-exec23", "zig", "asan", "tsan", "std")


def positive(value):
    number = int(value)
    if number < 1:
        raise argparse.ArgumentTypeError("expected a positive integer")
    return number


def options():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lanes", nargs="+", choices=LANES, default=LANES,
                        help="default: all lanes (std runs standard-only on LLVM)")
    parser.add_argument("--workers", type=positive, default=1, help="concurrent lanes (default: 1)")
    parser.add_argument("--build-jobs", type=positive, help="per lane (default: available CPUs / lanes)")
    parser.add_argument("--fixture-jobs", type=positive, default=4, help="per lane (default: 4)")
    parser.add_argument("--probe-jobs", type=positive, default=1, help="per lane (default: 1)")
    parser.add_argument("--prebuild-probes", action="store_true")
    parser.add_argument("--keep", action="store_true", help="retain clones even on success")
    args = parser.parse_args()
    if len(set(args.lanes)) != len(args.lanes):
        parser.error("each lane may be selected only once")
    args.workers = min(args.workers, len(args.lanes))
    if args.build_jobs is None:
        args.build_jobs = max(1, len(os.sched_getaffinity(0)) // args.workers)
    return args


def git(repo, *args):
    return subprocess.check_output(
        ["git", "-c", "submodule.recurse=false", *args], cwd=repo,
        env=dict(os.environ, GIT_ALLOW_PROTOCOL="file", GIT_OPTIONAL_LOCKS="0"),
        text=True, stderr=subprocess.PIPE).strip()


def snapshot(root):
    for repo in (root, root / GTEST):
        if not (repo / ".git").exists():
            raise ValueError(f"missing checkout at {repo}")
        if git(repo, "status", "--porcelain", "--ignore-submodules=none", "-unormal"):
            raise ValueError(f"verification requires a clean checkout at {repo}")
    head = git(root, "rev-parse", "HEAD")
    google = git(root / GTEST, "rev-parse", "HEAD")
    if google != git(root, "rev-parse", f"{head}:{GTEST}"):
        raise ValueError("GoogleTest HEAD differs from the recorded gitlink")
    return head, google


def run_lane(lane, folder, revisions, args):
    start, clock = time.time_ns() // 1_000_000, time.monotonic()
    folder.mkdir()
    source = folder / "source"
    env = dict(os.environ, FORGE_TIMING_FILE=str(folder / "timing.tsv"),
               FORGE_BUILD_JOBS=str(args.build_jobs), FORGE_FIXTURE_JOBS=str(args.fixture_jobs),
               FORGE_PROBE_JOBS=str(args.probe_jobs))
    # Both sanitizer lanes need their own probe directory under their mount.
    env.pop("FORGE_IO_URING_PROBE_BUILD_DIR", None)
    if args.prebuild_probes:
        env["FORGE_PREBUILD_PROBES"] = "1"
    else:
        env.pop("FORGE_PREBUILD_PROBES", None)
    cmd = (["scripts/verify-standard-only.sh", "llvm"] if lane == "std"
           else ["scripts/verify-native.sh", lane])
    with (folder / "verify.log").open("w") as log:
        try:
            # Private :Z mounts must never relabel another checkout's inodes.
            for path, sha in zip((Path("."), GTEST), revisions):
                git(folder, "clone", "--local", "--no-hardlinks", "--no-checkout",
                    "--no-tags", str(ROOT / path), str(source / path))
                git(source / path, "checkout", "--quiet", "--detach", sha)
            if snapshot(source) != revisions:
                raise ValueError("clone does not match the requested revisions")
            rc = subprocess.run(cmd, cwd=source, env=env, stdin=subprocess.DEVNULL,
                                stdout=log, stderr=subprocess.STDOUT).returncode
            if not rc and snapshot(source) != revisions:
                raise ValueError("verification changed the checkout")
        except (OSError, ValueError, subprocess.CalledProcessError) as error:
            print(getattr(error, "stderr", None) or error, file=log)
            rc = 2
    return start, round((time.monotonic() - clock) * 1000), rc if rc >= 0 else 128 - rc


def main():
    args = options()
    # Hooks and Git aliases may export the caller's worktree and index.
    # All Git commands below must operate on their explicit checkout.
    for key in git(ROOT, "rev-parse", "--local-env-vars").splitlines():
        os.environ.pop(key, None)
    revisions = snapshot(ROOT)
    parent = ROOT / "build" / "review"
    parent.mkdir(parents=True, exist_ok=True)
    run = Path(tempfile.mkdtemp(prefix="linux-", dir=parent))
    print(f"HEAD {revisions[0]}  results {run}", flush=True)
    pending = iter(args.lanes)
    running = {}
    status = 0

    def interrupt(*_):
        nonlocal status
        status = 130

    signal.signal(signal.SIGINT, interrupt)
    with (run / "summary.tsv").open("w", buffering=1) as summary, ThreadPoolExecutor(args.workers) as pool:
        print("head\tgoogletest\tlane\tstart_ms\telapsed_ms\trc", file=summary)
        while True:
            while not status and len(running) < args.workers:
                lane = next(pending, None)
                if lane is None:
                    break
                print(f"{lane} starting", flush=True)
                running[pool.submit(run_lane, lane, run / lane, revisions, args)] = lane
            if not running:
                break
            # Drain every result already available before dispatching more work.
            for done in wait(running, return_when=FIRST_COMPLETED).done:
                lane = running.pop(done)
                start, elapsed, rc = done.result()
                print(*revisions, lane, start, elapsed, rc, sep="\t", file=summary)
                print(f"{lane} exit {rc}  {elapsed / 1000:.1f}s", flush=True)
                status = status or rc
    if not status and not args.keep:
        for lane in args.lanes:
            shutil.rmtree(run / lane / "source")
    return status


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))

#!/usr/bin/env python3
"""Replay the parallel backend source mutations with Python 3.9+ and CMake/CTest."""
import argparse
import contextlib
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import re
import signal
import stat
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
VARIANTS = ROOT / "formal/parallel_backend/variants"
WORK = Path("build/i1a-variants/replay")
PREPARED = ROOT / WORK / "prepared"
SOURCE = "src/std/parallel_scheduler/default_pool.cpp"
ID = re.compile(r"V\d{2}[a-z]?\Z")
HUNK = re.compile(rb"@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@[^\n]*\n")
NO_NEWLINE = b"\\ No newline at end of file\n"


def sha(data):
    return hashlib.sha256(data).hexdigest()


def require(condition, message):
    if not condition:
        raise ValueError(message)


def lf_lines(data):
    parts = data.split(b"\n")
    return [part + b"\n" for part in parts[:-1]] + ([parts[-1]] if parts[-1] else [])


def apply_diff(original, patch):
    """Apply a single-file unified diff at the stated old and new offsets."""
    lines = lf_lines(patch)
    old = lf_lines(original)
    require(len(lines) >= 3, "expected a nonempty unified diff")
    for line, marker in zip(lines[:2], ("--- a/", "+++ b/")):
        path, _, _ = line.rstrip(b"\n").partition(b"\t")
        require(path == (marker + SOURCE).encode(), "wrong unified diff file header")
    new = []
    cursor, i = 0, 2
    while i < len(lines):
        match = HUNK.fullmatch(lines[i])
        require(match, f"patch line {i + 1}: invalid hunk header")
        a, ac, b, bc = (int(n) if n is not None else 1 for n in match.groups())
        a, b = a - (ac != 0), b - (bc != 0)
        require(cursor <= a <= len(old) and 0 <= b,
                f"patch line {i + 1}: invalid or overlapping hunk position")
        new.extend(old[cursor:a])
        require(len(new) == b, f"patch line {i + 1}: wrong destination offset")
        cursor, i, used_old, used_new = a, i + 1, 0, 0
        require(ac or bc, f"patch line {i}: empty hunk")
        while used_old < ac or used_new < bc:
            require(i < len(lines) and lines[i][:1] in (b" ", b"-", b"+"),
                    f"patch line {i + 1}: truncated or invalid hunk")
            kind, payload = lines[i][:1], lines[i][1:]
            require(payload.endswith(b"\n"), f"patch line {i + 1}: missing diff newline")
            i += 1
            if i < len(lines) and lines[i] == NO_NEWLINE:
                payload, i = payload[:-1], i + 1
            if kind != b"+":
                require(cursor < len(old) and old[cursor] == payload,
                        f"patch line {i}: exact context mismatch at source line {cursor + 1}")
                cursor += 1
                used_old += 1
            if kind != b"-":
                new.append(payload)
                used_new += 1
            require(used_old <= ac and used_new <= bc, f"patch line {i}: wrong hunk counts")
    new.extend(old[cursor:])
    require(all(line.endswith(b"\n") for line in new[:-1]), "non-final line lacks newline")
    return b"".join(new)


def write_atomic(path, data, mode=None):
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp = tempfile.mkstemp(prefix=f".{path.name}.", dir=path.parent)
    try:
        with os.fdopen(fd, "wb") as handle:
            handle.write(data)
        if mode is not None:
            os.chmod(tmp, mode)
        # A fresh mtime forces recompilation even when swapping V00 over V00.
        os.replace(tmp, path)
    finally:
        Path(tmp).unlink(missing_ok=True)


def write_json(path, data):
    write_atomic(path, (json.dumps(data, indent=2, ensure_ascii=True) + "\n").encode())


def read_manifest():
    manifest = json.loads((VARIANTS / "manifest.json").read_text(encoding="utf-8"))
    require(manifest["schema"] == 1 and manifest["source"] == SOURCE, "wrong manifest schema or source")
    return manifest


def prepare():
    manifest = read_manifest()
    original = (VARIANTS / "input/default_pool.orig.cpp").read_bytes()
    sources = {"V00": original}
    for patch in sorted(VARIANTS.glob("*.patch")):
        variant = patch.stem
        require(ID.fullmatch(variant) and variant not in sources,
                f"{patch}: invalid or duplicate variant id")
        try:
            sources[variant] = apply_diff(original, patch.read_bytes())
        except ValueError as exc:
            raise ValueError(f"{patch}: {exc}") from exc
    require(len(sources) > 1, "no variant diffs found")
    hashes = {variant: sha(data) for variant, data in sources.items()}
    require(hashes["V00"] == manifest["original_sha256"], "original and manifest do not match")
    require(hashes == manifest["variants"], "patched variants do not match manifest")
    for variant, data in sorted(sources.items()):
        write_atomic(PREPARED / f"{variant}.cpp", data)
    print(f"Prepared {len(hashes) - 1} mutations and V00")


@contextlib.contextmanager
def exclusive(path):
    # Keep the lock file in place so parallel invocations lock the same inode.
    path.parent.mkdir(parents=True, exist_ok=True)
    with path.open("a+b") as handle:
        try:
            if os.name == "nt":
                import msvcrt
                handle.seek(0)
                msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(handle.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as exc:
            raise ValueError(f"cannot acquire replay lock {path}: {exc}") from exc
        yield


@contextlib.contextmanager
def installed(source, data, original, expected_hash):
    require(sha(source.read_bytes()) == expected_hash,
            f"{source}: live source differs from the original, refusing to overwrite")
    mode = stat.S_IMODE(source.stat().st_mode)
    try:
        write_atomic(source, data, mode)
        yield
    finally:
        # A second Ctrl-C or TERM must not interrupt restoration.
        handlers = {kind: signal.signal(kind, signal.SIG_IGN) for kind in (signal.SIGINT, signal.SIGTERM)}
        try:
            write_atomic(source, original, mode)
            require(sha(source.read_bytes()) == expected_hash, f"{source}: restoration hash mismatch")
        finally:
            for kind, handler in handlers.items():
                signal.signal(kind, handler)


def mapped(path, mappings):
    for host, guest in mappings:  # deepest mount takes precedence
        try:
            relative = path.relative_to(host)
        except ValueError:
            continue
        return str(guest.joinpath(*relative.parts))
    require(not mappings, f"no --map-path covers {path}")
    return str(path)


def child_command(argv, log, cwd, env):
    with log.open("wb") as handle:
        handle.write((json.dumps(argv, ensure_ascii=True) + "\n").encode())
        handle.flush()
        # Isolate the POSIX command tree so an interrupt stops its descendants
        # too. On Windows keep the console shared so Ctrl-C reaches MSBuild/CTest.
        with subprocess.Popen(argv, cwd=cwd, env=env, stdout=handle, stderr=subprocess.STDOUT,
                              start_new_session=os.name != "nt") as process:
            try:
                return process.wait()
            except KeyboardInterrupt:
                if os.name == "nt":
                    process.kill()
                else:
                    with contextlib.suppress(ProcessLookupError):
                        os.killpg(process.pid, signal.SIGTERM)
                    with contextlib.suppress(subprocess.TimeoutExpired):
                        process.wait(timeout=3)
                    with contextlib.suppress(ProcessLookupError):
                        os.killpg(process.pid, signal.SIGKILL)
                raise


def read_output(path):
    return path.read_bytes().decode("utf-8", errors="replace").split("\n", 1)[1]


COMPLETED = re.compile(
    r"^\s*(?:\d+/\d+\s+)?Test\s+#(\d+):\s+(.+?)\s+\.{2,}\s*"
    r"(.+?)\s+\d+(?:\.\d+)?\s+sec\s*$", re.M)
VERBOSE = re.compile(r"^\s*(\d+):[ \t]?(.*)$")
SANITIZER = re.compile(
    r"\b(AddressSanitizer|LeakSanitizer|ThreadSanitizer|UndefinedBehaviorSanitizer)\s*:\s*([^\r\n]*)|"
    r"\bruntime error:[ \t]*([^\r\n]+)|\b((?:[A-Za-z]+)?Sanitizer: CHECK failed[^\r\n]*)", re.I)
SOURCE_CHECK = re.compile(
    r"^.*?\.(?:cpp|cxx|cc|c|hpp|hxx|hh|h|ipp|ixx|inl)"
    r"(?::\d+(?::\d+)?:|\(\d+(?:,\d+)?\)\s*:?)\s*\S.*$", re.M | re.I)
NAMED_CHECK = re.compile(
    r"^.*(?:assertion (?:failed|.* failed)|check failed|missing child evidence|"
    r"I1a instrumented fixture has no firing|expected status 77 and restoration reason).*$",
    re.M | re.I)
TRAP = re.compile(r"illegal(?: instruction)?\b|SIGILL\b|0x[cC]000001[dD]\b|"
                  r"-1073741795\b|3221225501\b", re.I)
TIMED = re.compile(r"timeout|timed\s+out", re.I)
# CMake can wrap a child status onto the next diagnostic line.
CHILD_STATUS = re.compile(r"\(status\s+([^()]+)\)")


def console_results(output, names):
    states = {}
    for number, name, status in COMPLETED.findall(output):
        if name in names:
            states[name] = [number, status, []]
    by_number = {number: log for number, _, log in states.values()}
    for line in output.splitlines():
        match = VERBOSE.match(line)
        if match and match[1] in by_number:
            by_number[match[1]].append(match[2])
    return {name: (status, "\n".join(log)) for name, (_, status, log) in states.items()}


def classify(status, output, junit_status=None, skipped=False):
    def result(kind, detail="", **fields):
        return {"classification": kind, **({"detail": detail.strip()} if detail.strip() else {}),
                **fields}

    # Intentional sanitizer and assertion controls are successes if CTest says so.
    if status == "Passed" or (not status and junit_status in ("run", "passed")):
        return result("passed")
    if re.fullmatch(r"(?:\*{3})?Skipped(?:\s*\(.*\))?|\*{3}Not Run\s*\(Disabled\)", status):
        return result("not_run", status, skipped=True)
    if junit_status in ("notrun", "disabled", "skipped") or skipped or re.search(
            r"Not Run|\bDisabled\b", status, re.I):
        return result("not_run", status or junit_status or "no result",
                      skipped=bool(skipped and not status))
    if not status and junit_status is None:
        return result("not_run", "no CTest result")

    child_status = [" ".join(value.split()) for value in CHILD_STATUS.findall(output)]
    process_status = " ".join([status] + child_status)
    if TIMED.search(process_status):
        return result("timeout", process_status)
    diagnostic = SANITIZER.search(output)
    if diagnostic:
        if diagnostic[3] is not None:
            return result("sanitizer", diagnostic[3], sanitizer="UBSan")
        family = {"addresssanitizer": "ASan", "leaksanitizer": "LSan",
                  "threadsanitizer": "TSan", "undefinedbehaviorsanitizer": "UBSan"}
        if diagnostic[1]:
            return result("sanitizer", diagnostic[2] or diagnostic[1],
                          sanitizer=family[diagnostic[1].lower()])
        return result("sanitizer", diagnostic[4], sanitizer="unspecified")
    # Most CMake wrappers forward the child's diagnostics, then add its status.
    named = SOURCE_CHECK.search(output) or NAMED_CHECK.search(output)
    if named:
        return result("assertion", named[0])
    if TRAP.search(process_status):
        return result("trap", process_status)
    if "expected fixture assertion not observed" in output and child_status == ["0"]:
        return result("assertion", "expected fixture assertion not observed")
    return result("crash", process_status or "failed without a named diagnostic")


def ctest_results(output, junit_file, names):
    states = console_results(output, names)
    xml = {}
    if junit_file is not None:
        require(junit_file.is_file(), f"CTest did not write {junit_file}")
        for case in ET.parse(junit_file).iter("testcase"):
            name = case.get("name")
            require(name in names and name not in xml, f"unexpected or duplicate JUnit row {name!r}")
            xml[name] = case
    require(states or xml, "CTest recorded no results, see raw log")
    rows = {}
    for name in names:
        status, output = states.get(name, ("", ""))
        case = xml.get(name)
        if case is None:
            rows[name] = classify(status, output)
        else:
            # CTest's XML failure message is often generic. Console preserves the
            # reason (e.g. SIGILL), while system-out preserves the test diagnostics.
            skipped = case.find("skipped")
            failure = case.find("failure")
            xml_status = case.get("status")
            if failure is not None:
                xml_status = "fail"
                require(status != "Passed", f"JUnit and console disagree for {name}")
                status = status or failure.get("message", "")
            report = "\n".join((case.findtext("system-out", ""), case.findtext("system-err", "")))
            rows[name] = classify(status, report + "\n" + output, xml_status, skipped is not None)
    return rows


def update_results(output, state):
    write_json(output / "results.json", state)
    names = state["tests"]
    lines = ["# Mutation replay", "",
             "A build failure applies to the whole variant. See results.json for diagnostic details.", "",
             "| Variant | Build | " + " | ".join(names) + " |",
             "|---|---|" + "---|" * len(names)]
    for variant, entry in state["variants"].items():
        cells = [entry["rows"].get(name, {}).get("classification", "—") for name in names]
        lines.append(f"| {variant} | {entry['build']} | " + " | ".join(cells) + " |")
    canary = state["variants"].get("V99", {}).get("rows", {})
    baseline = state["variants"].get("V00", {}).get("rows", {})
    if canary:
        survivors = [name for name in names
                     if baseline[name]["classification"] == canary[name]["classification"] == "passed"]
        lines += ["", "## V99 coverage", "",
                  "Passed on both V00 and V99 (did not reach the canary)", ""]
        lines += [f"- `{name}`" for name in survivors] or ["None."]
        not_run = [name for name in names if canary[name]["classification"] == "not_run"]
        if not_run:
            lines += ["", "Not run on V99 (no coverage conclusion)", ""]
            lines += [f"- `{name}`" for name in not_run]
    write_atomic(output / "matrix.md", ("\n".join(lines) + "\n").encode())


def reclassify(directories):
    for directory in directories:
        output = directory.resolve()
        with exclusive(output / ".run.lock"):
            state = json.loads((output / "results.json").read_text(encoding="utf-8"))
            names = state["tests"]
            changes = []
            for variant, entry in state["variants"].items():
                if entry["build"] != "built":
                    continue  # No CTest run to reclassify.
                require(ID.fullmatch(variant), f"{output}: invalid recorded variant {variant!r}")
                log = output / f"{variant}-ctest.log"
                # The saved invocation records whether this CTest supported JUnit.
                command, _, console = log.read_bytes().partition(b"\n")
                report = output / f"{variant}-ctest.xml" if "--output-junit" in json.loads(command) else None
                rows = ctest_results(console.decode("utf-8", errors="replace"), report, names)
                for name, row in rows.items():
                    old, new = entry["rows"][name]["classification"], row["classification"]
                    if old != new:
                        changes.append(f"{output}: {variant} {name}: {old} -> {new}")
                entry["rows"] = rows
            update_results(output, state)
        for change in changes:
            print(change)
    return 0


def cache_values(path):
    items = {}
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        match = re.match(r"^([^#/][^:]*):\w+=(.*)$", line)
        if match:
            items[match[1]] = match[2]
    return items


def run(args):
    root, build, output = (path.resolve() for path in (args.source_root, args.build_dir, args.output_dir))
    source = root / SOURCE
    manifest = read_manifest()
    hashes = manifest["variants"]
    original = (VARIANTS / "input/default_pool.orig.cpp").read_bytes()
    expected_hash = manifest["original_sha256"]
    require(sha(original) == expected_hash == hashes["V00"], "original and manifest do not match")
    ids = list(dict.fromkeys(["V00"] + (sorted(hashes) if args.all else args.variants)))
    data = {}
    for variant in ids:
        require(ID.fullmatch(variant) and variant in hashes, f"unknown variant {variant!r}")
        data[variant] = (PREPARED / f"{variant}.cpp").read_bytes()
        require(sha(data[variant]) == hashes[variant], f"prepared {variant} does not match manifest")

    mappings = sorted([(Path(host).resolve(), PurePosixPath(guest)) for host, guest in args.map_path],
                      key=lambda item: -len(item[0].parts))
    require(all(guest.is_absolute() for _, guest in mappings), "--map-path guest must be absolute")
    require(not mappings or args.prefix, "--map-path requires --prefix")
    root_arg, build_arg = (mapped(path, mappings) for path in (root, build))
    cache = cache_values(build / "CMakeCache.txt")
    cached_root = cache.get("CMAKE_HOME_DIRECTORY", "")
    if not mappings and cached_root:
        cached_root = str(Path(cached_root).resolve())
    require(os.path.normcase(root_arg) == os.path.normcase(cached_root),
            f"CMake cache is bound to {cached_root!r}, not {root_arg!r}")
    require(args.config or not cache.get("CMAKE_CONFIGURATION_TYPES"),
            "--config is required for multi-config generators")

    env = os.environ.copy()
    env["LC_ALL"] = "C"
    supplied_env = {}
    for entry in args.env:
        key, sep, val = entry.partition("=")
        require(key and sep, f"expected --env NAME=VALUE, got {entry!r}")
        supplied_env[key] = val
        env[key] = val
    prefix = args.prefix or []
    config = ["-C", args.config] if args.config else []
    ctest = prefix + [args.ctest]
    selection = ctest + ["--test-dir", build_arg, *config, "-R", args.regex]
    build_cmd = prefix + [args.cmake, "--build", build_arg, "--parallel", str(args.build_jobs)]
    if args.config:
        build_cmd += ["--config", args.config]
    build_cmd += ["--target", *args.targets]
    test_cmd = selection + ["--timeout", str(args.timeout),
                            "-j", str(args.parallel), "-V", "--output-on-failure"]
    cache_keys = ("CMAKE_GENERATOR", "CMAKE_CXX_COMPILER", "CMAKE_CXX_STANDARD",
                  "CMAKE_CXX_FLAGS", "CMAKE_EXE_LINKER_FLAGS", "CMAKE_BUILD_TYPE", "FORGE_")
    identity = {"source": str(root), "build": str(build), "manifest": manifest,
                "configuration": {k: v for k, v in cache.items() if k.startswith(cache_keys)},
                "build_command": build_cmd, "test_command": test_cmd,
                "env": {key: sha(val.encode()) for key, val in supplied_env.items()}}
    with exclusive(root / WORK / ".source.lock"), exclusive(output / ".run.lock"):
        require(sha(source.read_bytes()) == expected_hash, f"{source}: source differs from original")
        help_log = output / "ctest-help.log"
        require(child_command(ctest + ["--help"], help_log, root, env) == 0,
                f"CTest help failed, see {help_log}")
        help_text = read_output(help_log)
        junit = "--output-junit" in help_text
        if "--no-tests=" in help_text:
            test_cmd.insert(len(selection), "--no-tests=error")
        if junit:
            mapped(output, mappings)  # Check the XML mount before touching the source.
        list_log = output / "ctest-list.log"
        require(child_command(selection + ["--show-only=json-v1"], list_log, root, env) == 0,
                f"CTest listing failed, see {list_log}")
        names = [test["name"] for test in json.loads(read_output(list_log))["tests"]]
        require(names and len(set(names)) == len(names), "CTest selection is empty or has duplicate names")
        state_path = output / "results.json"
        if state_path.exists():
            state = json.loads(state_path.read_text(encoding="utf-8"))
            require(state["identity"] == identity and state["tests"] == names,
                    "run configuration or test set changed; choose a new --output-dir")
        else:
            state = {"identity": identity, "tests": names, "variants": {}}
        update_results(output, state)
        for variant in ids:
            if variant in state["variants"]:
                print(f"{variant}: recorded, skipping", flush=True)
                entry = state["variants"][variant]
            else:
                print(f"{variant}: build and test", flush=True)
                with installed(source, data[variant], original, expected_hash):
                    ret = child_command(build_cmd, output / (variant + "-build.log"), root, env)
                    entry = {"build": "build_failed" if ret else "built",
                             "build_exit": ret, "rows": {}}
                    if not ret:
                        ctest_log = output / (variant + "-ctest.log")
                        report_host = output / (variant + "-ctest.xml") if junit else None
                        cmd = test_cmd
                        if report_host is not None:
                            report_host.unlink(missing_ok=True)
                            cmd = test_cmd + ["--output-junit", mapped(report_host, mappings)]
                        ret = child_command(cmd, ctest_log, root, env)
                        entry["ctest_exit"] = ret
                        entry["rows"] = ctest_results(read_output(ctest_log), report_host, names)
                state["variants"][variant] = entry
                update_results(output, state)
            if variant == "V00" and (entry["build_exit"] or entry.get("ctest_exit") != 0 or
                                    any(row["classification"] != "passed" and not row.get("skipped")
                                        for row in entry["rows"].values())):
                print(f"V00 did not pass; replay stopped. See {output / 'matrix.md'}", file=sys.stderr)
                return 1
        print(f"Results: {output / 'matrix.md'}")
    return 0


def positive(value):
    number = int(value)
    if number < 1:
        raise argparse.ArgumentTypeError("expected a positive integer")
    return number


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="action", required=True)
    sub.add_parser("prepare", help="apply and hash all recorded diffs")
    reclass = sub.add_parser("reclassify", help="refresh results and matrices from saved CTest records")
    reclass.add_argument("directories", type=Path, nargs="+", metavar="DIR")
    replay = sub.add_parser("run", help="build and test a configured lane")
    replay.add_argument("--source-root", type=Path, required=True)
    replay.add_argument("--build-dir", type=Path, required=True)
    replay.add_argument("--output-dir", type=Path, default=ROOT / "build/i1a-variants/logs/replay")
    ids = replay.add_mutually_exclusive_group(required=True)
    ids.add_argument("--variants", nargs="+", metavar="ID")
    ids.add_argument("--all", action="store_true")
    replay.add_argument("--targets", nargs="+", required=True)
    replay.add_argument("--config", help="e.g. Debug for Visual Studio")
    replay.add_argument("--regex", default="^execution_i1[ab]_")
    replay.add_argument("--timeout", type=positive, default=120, help="CTest default timeout in seconds")
    replay.add_argument("--parallel", type=positive, default=1, help="CTest jobs")
    replay.add_argument("--build-jobs", type=positive, default=1)
    replay.add_argument("--env", action="append", default=[], metavar="NAME=VALUE")
    replay.add_argument("--cmake", default="cmake")
    replay.add_argument("--ctest", default="ctest")
    replay.add_argument("--map-path", nargs=2, action="append", default=[], metavar=("HOST", "GUEST"))
    replay.add_argument("--prefix", nargs=argparse.REMAINDER, help="command prefix, must be the last option")
    args = parser.parse_args()
    if args.action == "prepare":
        prepare()
        return 0
    if args.action == "reclassify":
        return reclassify(args.directories)
    return run(args)


def interrupt(_signum, _frame):
    raise KeyboardInterrupt


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, interrupt)
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        print("Replay interrupted; any installed mutation was restored.", file=sys.stderr)
        sys.exit(130)
    except (OSError, ValueError, ET.ParseError, KeyError) as exc:
        print(f"replay: {exc}", file=sys.stderr)
        sys.exit(2)

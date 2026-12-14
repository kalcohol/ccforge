#!/usr/bin/env python3
"""Permanent I1a source, documentation and configuration regression checks."""

import argparse
import json
import runpy
import os
from pathlib import Path
import re
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
_gate = runpy.run_path(str(ROOT / "scripts/check-layering.py"))
CPP_TOKENS, SPLICE, blank = (_gate[name] for name in ("CPP_TOKENS", "SPLICE", "blank"))


def require(condition, message):
    if not condition:
        raise SystemExit(message)


def check_lock_bullet(text, label):
    for term in ("formal/engine/", "I1-M", "I1a", "I1b", "I2b.1", "I2b.2",
                 "full requalification", "every model", "stop condition"):
        require(term in text, f"{label}: pool lock bullet lacks {term}")


HELPER = "scripts/verify-i1a-gcc-sanitizers.sh"
TLS = re.compile(r"\b(?:thread_local|__thread)\b|__declspec\s*\(\s*thread\b")


def read(path):
    return path.read_text(encoding="utf-8")


def check_no_tls(code, label):
    require(not TLS.search(CPP_TOKENS.sub(blank, SPLICE.sub("", code))),
            f"I1a exit {label} instrumentation must not use thread-storage objects")


def row(text, reference, next_bullet):
    require(reference in text, f"I1a documentation is missing {reference}")
    return re.split(next_bullet, text.split(reference, 1)[1], maxsplit=1)[0].lower()


def check_progress(banner, ledger):
    progress = row(banner, "T10-65", r"\n[ \t]*//[ \t]*-")
    for terms in ((r"\bworker\b", r"\b(?:entry|enter\w*)\b"),
                  (r"\brunnable\b", r"\bschedul\w*\b"),
                  (r"\bmutex\b", r"\b(?:contention|admi\w*)\b")):
        require(all(re.search(term, progress) for term in terms), f"I1a T10-65 progress subjects missing: {terms}")
    exit_row = row(ledger, "T9-41", r"\n[ \t]*- ")
    require(all(re.search(term, exit_row) for term in (r"t9-43", r"\bj\b", r"\bnative\b",
                                                     r"\bwait\b", r"\bexit\b", r"\bdesign\b")),
            "I1a ledger is missing T9-43 after J")


def check_helper_ref(testing):
    require(HELPER in testing, "I1a testing guide is missing the separate GCC sanitizer helper reference")


def source_and_docs(root, handoff):
    for instrumentation in ("allocations.cpp", "worker_identity.hpp"):
        path = root / f"test/execution/runtime/test_execution_parallel_backend_{instrumentation}"
        check_no_tls(read(path), instrumentation)
    check_progress(read(root / "backport/cpp26/execution.hpp"),
                   read(root / "docs/roadmap/execution-conformance-ledger.md"))
    if handoff:
        quoted_lock = re.search(r"^> .*default_pool\.cpp.*\n(?:>.*\n)+", read(handoff), re.M)
        require(quoted_lock, "I1a handoff has no draft pool lock bullet")
        check_lock_bullet(quoted_lock[0], "I1a handoff")
    # The owner applies this at landing. Check the real bullet once present.
    agents = root / "AGENTS.md"
    if agents.exists():
        lock = re.search(r"^- `src/std/parallel_scheduler/default_pool\.cpp`[^\n]*(?:\n[ \t]+[^\n]+)*",
                         read(agents), re.M)
        if lock:
            check_lock_bullet(lock[0], "AGENTS.md")
    check_helper_ref(read(root / "docs/testing.md"))
    print("I1a allocation lifetime and documentation guards passed")


def helper_self_test(helper):
    # Only this checked-in helper is executed. No commands are read from Markdown.
    stub = """#!/usr/bin/env bash
set -eu
case "$*" in
    *i1a-gcc-address*) lane=address ;;
    *i1a-gcc-undefined*) lane=undefined ;;
    *) exit 99 ;;
esac
if [[ ${0##*/} == ctest ]]; then
    step=ctest
elif [[ $1 == --build ]]; then
    step=build
else
    step=configure
    [[ " $* " == *" -fsanitize=$lane "* ]] || exit 99
fi
echo "$lane:$step"
if [[ ${failure:-} == "$lane:$step" ]]; then exit 19; fi
if [[ ${failure:-} == "$lane:empty" && $step == ctest && " $* " == *" --no-tests=error "* ]]; then exit 31; fi
"""
    events = [f"{lane}:{step}" for lane in ("address", "undefined") for step in ("configure", "build", "ctest")]
    with tempfile.TemporaryDirectory(prefix="i1a-helper-") as tmp:
        for name in ("cmake", "ctest"):
            path = Path(tmp) / name
            path.write_text(stub, encoding="utf-8")
            path.chmod(0o755)

        def run(failure):
            return subprocess.run(["bash", str(helper.resolve())], cwd=tmp, capture_output=True, text=True,
                                  env=dict(os.environ, PATH=tmp + os.pathsep + os.environ["PATH"], failure=failure))

        good = run("")
        require(good.returncode == 0 and good.stdout.splitlines() == events,
                "I1a sanitizer helper did not run both clean lanes")
        for event in events + ["address:empty", "undefined:empty"]:
            bad = run(event)
            require(bad.returncode != 0 and event.replace(":empty", ":ctest") in bad.stdout.splitlines(),
                    f"I1a sanitizer helper masks {event} failure")


def trap_self_test(root):
    execution = root / "test/execution"
    matcher = execution / "parallel_backend_sanitizers.cmake"
    child = execution / "parallel_backend_child.cmake"
    with tempfile.TemporaryDirectory(prefix="i1a-ubsan-trap-") as tmp:
        script, proof = Path(tmp) / "matcher.cmake", Path(tmp) / "ubsan"
        script.write_text(f'''
cmake_minimum_required(VERSION 3.20)
include("{matcher.as_posix()}")
function(check expected flags)
    _forge_i1a_instruments(actual "${{flags}}")
    if(NOT actual STREQUAL expected)
        message(FATAL_ERROR "${{flags}}: expected '${{expected}}', got '${{actual}}'")
    endif()
endfunction()
check(undefined "-fsanitize=undefined")
check(undefined-trap "-fsanitize=undefined -fsanitize-trap=alignment,undefined")
check(undefined "-fsanitize=undefined -fsanitize-trap=undefined -fno-sanitize-trap=undefined")
check(undefined-trap "-fsanitize=undefined -fno-sanitize-trap=all -fsanitize-trap=all")
check(undefined "-fsanitize=undefined -fsanitize-trap=all -fno-sanitize-trap=all")
check(undefined-trap "-fsanitize-undefined-trap-on-error -fsanitize=undefined")
check(undefined "-fsanitize=undefined -fsanitize-undefined-trap-on-error -fno-sanitize-undefined-trap-on-error")
check(undefined-trap "-fsanitize=undefined -fsanitize-trap")
check(undefined "-fsanitize=undefined -fsanitize-trap -fno-sanitize-trap")
check(undefined-trap "-fsanitize=undefined -fsanitize-trap=signed-integer-overflow")
check(undefined "-fsanitize=undefined -fsanitize-trap=alignment,undefined-extra -DOPT=-fsanitize-trap=undefined")
check("" "-fsanitize=undefined -fsanitize-trap=undefined -fno-sanitize=undefined")
''', encoding="utf-8")
        subprocess.run(["cmake", "-P", str(script)], check=True)
        args = ["-DTEST_BINARY=cmake", "-DEXPECT_TRAP=ON", f"-DCONTROL_PROOF={proof}",
                "-DCHILD_TIMEOUT=1", "-P", str(child)]
        for row, status in (("-E;true", "0"), ("-E;echo;Illegal instruction", "0"),
                            ("-E;false", "1"), ("-E;sleep;5", "Process terminated due to timeout")):
            proof.write_text("stale proof\n", encoding="utf-8")
            result = subprocess.run(["cmake", f"-DTEST_ROW={row}", *args],
                                    capture_output=True, text=True, encoding="utf-8")
            require(result.returncode != 0 and f"did not trap (status {status})" in " ".join(result.stderr.split())
                    and not proof.exists(), f"I1a trap child did not reject {row!r} without proof: {result.stderr}")
    print("I1a UBSan trap matcher and child-status controls passed")


def self_test(root):
    def rejects(check, *args):
        try:
            check(*args)
        except SystemExit:
            return
        raise SystemExit(f"I1a negative control passed: {check.__name__}")

    diagnostic = r'const char* note = R"(do not add thread_local storage)"; // thread_local'
    check_no_tls(diagnostic, "diagnostic-string positive")
    rejects(check_no_tls, "constinit thread_local bool count = false;", "old TLS declaration")
    banner = "// - T10-65: a launched worker eventually enters its entry function.\n" \
             "//   Mutex admission follows when contention stops. Schedule each runnable thread."
    ledger = "- **T9-41.** Post-J (T9-43), revisit native idle wait or a redesigned exit design."
    check_progress(banner, ledger)
    rejects(check_progress, "// - See the I1a ledger rows for these reliances and the thread-progress contract.", ledger)
    rejects(check_progress, banner, "- **Exit-time synchronization (T9-41).** The ISO-only guarantee "
            "is available through a replacement backend.")
    check_helper_ref(f"Run `{HELPER}` for the two GCC sanitizer lanes.")
    rejects(check_helper_ref, "for sanitizer in address undefined; do")
    helper_self_test(root / HELPER)
    trap_self_test(root)
    with tempfile.TemporaryDirectory(prefix="i1a-nm-") as tmp:
        stub, output = Path(tmp) / "nm", Path(tmp) / "witness.cpp"
        stub.write_text('#!/usr/bin/env bash\nprintf "%s\\n" "$listing"\n', encoding="utf-8")
        stub.chmod(0o755)
        scanner = root / "test/execution/parallel_backend_ubsan_witness.cmake"
        for listing, expected in (("                 U __ubsan_handle_add_overflow", "true"),
                                  ("_memset\n___ubsan_handle_add_overflow", "true"),
                                  ("                 U __asan_report_load8", "false")):
            subprocess.run(["cmake", f"-DNM={stub}", f"-DOUTPUT={output}", "-P", str(scanner)], check=True,
                           env=dict(os.environ, listing=listing))
            require(f"has_ubsan = {expected};" in read(output), f"I1a UBSan reference control failed for {listing!r}")
    print("I1a lexical guards, symbol witness and sanitizer helper controls passed")


def registration():
    # Exercise CTest's real selection without building any fixture or needing
    # a Forge SDK. Apply the fake flags only after compiler detection.
    trap_flags = "-fsanitize=undefined -fsanitize-trap=undefined"
    config = """
    cmake_minimum_required(VERSION 3.20)
    project(I1aRegistration LANGUAGES CXX)
    enable_testing()
    set(CMAKE_CXX_FLAGS_DEBUG "${debug_flags}")
    set(CMAKE_CXX_FLAGS_RELEASE "${release_flags}")
    add_library(forge_std INTERFACE)
    function(_forge_test_owner output)
        set(${output} forge_std PARENT_SCOPE)
    endfunction()
    function(forge_detect_cxx_source_compiles output)
        set(${output} OFF PARENT_SCOPE)
    endfunction()
    set(FORGE_ROOT_DIR "@HERE@/../..")
    set(FORGE_EXECUTION_TEST_ROOT "@HERE@")
    set(FORGE_EXECUTION_RUNTIME_DIR "@HERE@/runtime")
    include("@HERE@/parallel_backend.cmake")
    _forge_i1a_instruments(msvc "/fsanitize=address /fsanitize=hwaddress")
    if(NOT msvc STREQUAL "address")
        message(FATAL_ERROR "MSVC ASan option must match exactly")
    endif()
    """
    with tempfile.TemporaryDirectory(prefix="i1a-registration-") as tmp:
        source = Path(tmp)
        (source / "CMakeLists.txt").write_text(config.replace("@HERE@", HERE.as_posix()), encoding="utf-8")
        for generator, build_type, release in (("Ninja Multi-Config", "", "-O2"),
                                                ("Ninja Multi-Config", "", trap_flags),
                                                ("Ninja", "Release", "-O2"),
                                                ("Ninja", "Debug", "-O2"),
                                                ("Ninja", "Release", "-fsanitize=hwaddress")):
            build = source / (f"{build_type or 'multi'}-{release}")
            subprocess.run(["cmake", "--no-warn-unused-cli", "-S", tmp, "-B", str(build), "-G", generator,
                            "-DCMAKE_CONFIGURATION_TYPES=Debug;Release", f"-DCMAKE_BUILD_TYPE={build_type}",
                            "-Ddebug_flags=-fsanitize=undefined -fsanitize=address -fno-sanitize=address",
                            f"-Drelease_flags={release}"],
                           check=True, stdout=subprocess.DEVNULL)
            for mode in (build_type,) if build_type else ("Debug", "Release"):
                ctest = ["ctest", "--test-dir", str(build), "--show-only=json-v1"]
                if not build_type:
                    ctest.extend(["-C", mode])
                tests = json.loads(subprocess.check_output(ctest, text=True, encoding="utf-8"))["tests"]
                selected = json.loads(subprocess.check_output(
                    [*ctest, "-R", "^execution_i1a_01_ordinary$"], text=True, encoding="utf-8"))["tests"]
                expected = {"execution_i1a_01_ordinary"}
                control = None
                if mode == "Debug":
                    control = "ubsan"
                elif release == trap_flags:
                    control = "ubsan-trap"
                if control:
                    expected.update((f"execution_i1a_control_{control}", "execution_i1a_remove_control_proofs"))
                require({t["name"] for t in selected} == expected,
                        f"{generator} {mode}: focused CTest selection did not match {expected}")
                require(any(t["name"] == "execution_i1a_remove_control_proofs" for t in tests) == bool(control),
                        f"{generator} {mode}: cleanup must be registered only with its controls")
                require(any(t["name"] == "execution_i1a_01_ordinary" for t in tests),
                        f"{generator} {mode}: runtime suite not registered")
                controls = {t["name"] for t in tests if t["name"].startswith("execution_i1a_control_")}
                require(controls == ({f"execution_i1a_control_{control}"} if control else set()),
                        f"{generator} {mode}: incorrect sanitizer controls {controls}")
                for test in tests:
                    if not re.match(r"execution_i1a_0[1-6]_", test["name"]):
                        continue
                    required = next((p["value"] for p in test["properties"] if p["name"] == "FIXTURES_REQUIRED"), [])
                    require(set(filter(None, required)) == ({f"i1a_{control}"} if control else set()),
                            f"{generator} {mode}: incorrect fixture dependencies for {test['name']}")
    print("I1a Debug/Release sanitizer registration checks passed")


def instrumentation():
    # Directory options are intentionally invisible to the registration flag matcher.
    config = """
    cmake_minimum_required(VERSION 3.20)
    project(I1aHiddenUBSan LANGUAGES CXX)
    set(CMAKE_CXX_STANDARD 23)
    set(CMAKE_CXX_EXTENSIONS OFF)
    enable_testing()
    find_package(Threads REQUIRED)
    find_library(FORGE_TEST_TBB_LIBRARY NAMES tbb)
    add_compile_options("$<$<CONFIG:Debug,Trap>:-fsanitize=undefined>" "$<$<CONFIG:Trap>:-fsanitize-trap=undefined>")
    add_link_options("$<$<CONFIG:Debug,Trap>:-fsanitize=undefined>" "$<$<CONFIG:Trap>:-fsanitize-trap=undefined>")
    add_library(forge_std INTERFACE)
    target_include_directories(forge_std INTERFACE "@ROOT@/backport")
    target_link_libraries(forge_std INTERFACE Threads::Threads)
    function(_forge_test_owner output)
        set(${output} forge_std PARENT_SCOPE)
    endfunction()
    function(forge_detect_cxx_source_compiles output)
        set(${output} OFF PARENT_SCOPE)
    endfunction()
    set(FORGE_ROOT_DIR "@ROOT@")
    set(FORGE_EXECUTION_TEST_ROOT "@HERE@")
    set(FORGE_EXECUTION_RUNTIME_DIR "@HERE@/runtime")
    include("@HERE@/parallel_backend.cmake")
    target_compile_options(test_execution_parallel_backend_provider PRIVATE "$<$<CONFIG:Provider>:-fsanitize=address>")
    foreach(target IN ITEMS test_execution_parallel_backend test_execution_parallel_backend_static)
        target_link_options(${target} PRIVATE "$<$<CONFIG:Provider>:-fsanitize=address>")
    endforeach()
    """
    with tempfile.TemporaryDirectory(prefix="i1a-hidden-ubsan-") as tmp:
        source = Path(tmp)
        build = source / "build"
        (source / "CMakeLists.txt").write_text(config.replace("@ROOT@", ROOT.as_posix())
                                               .replace("@HERE@", HERE.as_posix()), encoding="utf-8")
        subprocess.run(["cmake", "-G", "Ninja Multi-Config", "-S", tmp, "-B", str(build),
                        "-DCMAKE_CONFIGURATION_TYPES=Debug;Trap;Provider;Release"], check=True)
        for mode in ("Debug", "Trap", "Provider", "Release"):
            subprocess.run(["cmake", "--build", str(build), "--config", mode, "--parallel", "4"], check=True)
            if mode == "Trap":
                for suffix in ("", "_static"):
                    witness = build / mode / f"test_execution_parallel_backend{suffix}_ubsan.cpp"
                    require("has_ubsan = false;" in read(witness), f"{witness.name}: trap objects reference UBSan handlers")
            ctest = ["ctest", "--test-dir", str(build), "-C", mode, "--no-tests=error", "--output-on-failure"]
            for test in ("execution_i1a_01_ordinary", "execution_i1a_02_identity-static"):
                result = subprocess.run([*ctest, "-R", f"^{test}$"], capture_output=True, text=True, encoding="utf-8")
                if mode != "Release":
                    proof = "asan" if mode == "Provider" else "ubsan"
                    require(result.returncode != 0 and f"no firing {proof} control" in result.stdout,
                            f"{test} ({mode}): unregistered {proof} instrumentation did not fail closed")
                else:
                    require(result.returncode == 0, f"{test}: ordinary Release did not pass")
    print("I1a provider ASan and report/trap UBSan fail closed without controls; ordinary Release passes")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=ROOT, help="source/docs snapshot to audit")
    parser.add_argument("--handoff", type=Path, help="also check the review-only AGENTS.md draft")
    parser.add_argument("--registration", action="store_true", help="check mixed CMake configurations (requires Ninja)")
    parser.add_argument("--instrumentation", action="store_true",
                        help="build unregistered UBSan controls (requires trap support on an ELF or Mach-O C++23 toolchain)")
    parser.add_argument("--self-test", action="store_true", help="run lexical, helper and UBSan trap controls")
    args = parser.parse_args()
    if args.registration:
        registration()
    elif args.instrumentation:
        instrumentation()
    elif args.self_test:
        self_test(args.root)
    else:
        source_and_docs(args.root, args.handoff)

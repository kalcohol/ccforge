#!/usr/bin/env python3
"""Prove a narrow comment-only change against a qualified pool commit (Python 3.9+)."""
import argparse
import json
from pathlib import Path
import re
import runpy
import subprocess
import sys

REPLAY = runpy.run_path(str(Path(__file__).with_name("replay-parallel-backend-variants.py")))
ROOT = REPLAY["ROOT"]
SOURCE = REPLAY["SOURCE"]
VARIANTS = REPLAY["VARIANTS"].relative_to(ROOT).as_posix()
LOCK = "formal/parallel_backend/source.lock"
FIDELITY = "formal/parallel_backend/FIDELITY-I1A-L.md"
CLAIMS = "formal/evidence/parallel_backend/claims.json"
MIRROR = VARIANTS + "/input/default_pool.orig.cpp"
MANIFEST = VARIANTS + "/manifest.json"
require = REPLAY["require"]
sha = REPLAY["sha"]
apply_diff = REPLAY["apply_diff"]
HUNK = REPLAY["HUNK"]

# This is intentionally a subset of C++ source. Keep spelling, whitespace
# between tokens, directive boundaries and all literal bytes. A block comment
# contributes a space. A line comment never consumes its terminating newline.
DIRECTIVE = re.compile(rb"#(?:include <[a-zA-Z0-9_]+>|if defined\(FORGE_EXECUTION_BACKPORT_ACTIVE\)|endif)")
LITERAL = re.compile(rb'''"(?:[^"\\\n]|\\[^\n])*"|'(?:[^'\\\n]|\\[^\n])*' '''.rstrip())
# Treat assertion macros conservatively, including vendor spellings like
# _ASSERTE. The language keyword static_assert is used in the pool.
LOCATION = re.compile(rb"%:|__LINE__|__builtin_(?:LINE|COLUMN)|source_location|\b(?!static_assert\b)\w*(?i:assert)")


def spelling(data):
    data.decode("utf-8")
    require(data.endswith(b"\n") and not re.search(rb"[\x00-\x08\x0b-\x1f\x7f]", data),
            "need LF-terminated lines without control bytes")
    require(not re.search(rb"\\[ \t]*\n|\?\?[=/()'<!>-]", data), "line splice or trigraph")
    out = bytearray()
    i = 0
    while i < len(data):
        if data.startswith(b"//", i):
            i = data.index(b"\n", i)
        elif data.startswith(b"/*", i):
            j = data.find(b"*/", i + 2)
            require(j >= 0, "unclosed comment")
            out.append(32)  # Newlines inside a comment do not terminate directives.
            i = j + 2
        elif data[i] in b"'\"":
            if i and data[i] == 34:
                require(data[i - 1] != ord("R"), "raw string")
            if i and data[i] == 39:
                require(not data[i - 1:i].isalnum(), "digit separator or prefixed character")
            literal = LITERAL.match(data, i)
            require(literal, "unsupported literal")
            out.extend(literal[0])
            i = literal.end()
        else:
            require(data[i] < 128 and data[i] != 92, "non-ASCII code or escape outside literal")
            out.append(data[i])
            i += 1
    lines = []
    for raw in bytes(out).split(b"\n"):
        line = raw.rstrip(b" \t")
        if not line:
            continue
        if b"#" in line:
            require(DIRECTIVE.fullmatch(line), "unsupported directive")
        require(not LOCATION.search(line), "location-sensitive or unsupported spelling")
        lines.append(line)
    return lines


def prove(old, new):
    require(spelling(old) == spelling(new), "non-comment spelling changed")


class MissingContext(ValueError):
    pass


def shifted(patch, old, new):
    """Keep entire hunk bodies. Move a hunk only to an unambiguous exact match."""
    before = apply_diff(old, patch)
    lines = REPLAY["lf_lines"](patch)
    source = REPLAY["lf_lines"](new)
    offsets = [k for k, line in enumerate(lines) if HUNK.fullmatch(line)]
    for k, end in zip(offsets, offsets[1:] + [len(lines)]):
        m = HUNK.fullmatch(lines[k])
        a, ac, b, bc = (int(x) if x is not None else 1 for x in m.groups())
        body = [s[1:] for s in lines[k+1:end] if s[:1] in (b" ", b"-")]
        require(len(body) == ac and ac and bc, "unsupported hunk form")
        matches = [j for j in range(len(source)) if source[j:j+ac] == body]
        if not matches:
            raise MissingContext("no exact context")
        require(len(matches) == 1, "ambiguous exact context")
        delta = matches[0] + 1 - a
        for group, pos in ((3, b), (1, a)):
            line = lines[k]
            lines[k] = line[:m.start(group)] + str(pos + delta).encode() + line[m.end(group):]
    result = b"".join(lines)
    prove(before, apply_diff(new, result))
    return result


def git(root, *args):
    return subprocess.check_output(["git", *args], cwd=root)


def checked_patch(patch, old, new, rebase):
    try:
        result = shifted(patch, old, new)
    except MissingContext:
        require(rebase is not None, "missing context, rebase and name with --rebased")
        prove(apply_diff(old, patch), apply_diff(new, rebase))
        return rebase
    require(rebase is None, "unnecessary manual rebase")
    return result


def check_refresh(previous, read, changed, base_lock, new):
    """Permit only quick-run metadata and the two derived digest updates."""
    lock = json.loads(read(LOCK))
    require(lock["tier"] == "quick" and lock["source_digest"] == sha(new)
            and isinstance(lock["assessment"], str) and lock["assessment"].strip(),
            "expected an assessed quick lock for the edited pool")
    fields = ("source_digest", "tier", "date", "python", "assessment", "configuration_count", "outcome_summary")
    require(lock == {**base_lock, **{k: lock[k] for k in fields}}, "quick lock changed protected fields")

    def check_digest(path, before, after):
        original = previous(path)
        require(original.count(before) == 1 and read(path) == original.replace(before, after),
                path + ": expected only the derived digest update")

    if FIDELITY in changed:
        marker = b"<!--g:source-digest-->`%s`<!--/g-->"
        check_digest(FIDELITY, marker % base_lock["source_digest"].encode(), marker % sha(new).encode())
    if CLAIMS in changed:
        pointers = [p for c in json.loads(previous(CLAIMS))["claims"] if c["id"] == "PB-0123"
                    for p in c["pointers"] if p.get("path") == MANIFEST]
        require(len(pointers) == 1, "missing or ambiguous manifest pointer")
        start, end = map(int, pointers[0]["lines"].split("-"))

        def digest(data):
            lines = REPLAY["lf_lines"](data)
            require(1 <= start <= end <= len(lines), "invalid manifest pointer")
            return sha(b"".join(lines[start - 1:end]))[:16].encode()

        old = digest(previous(MANIFEST))
        require(old == pointers[0]["digest"].encode(), "base manifest pointer mismatch")
        check_digest(CLAIMS, old, digest(read(MANIFEST)))


def check(base, sync, rebased, *, root=ROOT):
    rev = git(root, "rev-parse", "--verify", "--end-of-options", base + "^{commit}").decode().strip()

    def previous(path):
        return git(root, "show", rev + ":" + path)

    def read(path):
        dest = root / path
        require(not dest.is_symlink(), "unexpected symlink")
        return dest.read_bytes()

    old = previous(SOURCE)
    new = read(SOURCE)
    base_lock = json.loads(previous(LOCK))
    require(base_lock["source"] == SOURCE and sha(old) == base_lock["source_digest"], "base source lock mismatch")
    manifest = json.loads(previous(MANIFEST))
    require(manifest["schema"] == 1 and manifest["source"] == SOURCE, "unexpected manifest")
    require(previous(MIRROR) == old and manifest["original_sha256"] == sha(old), "base V00 mismatch")
    prove(old, new)
    paths = {name: VARIANTS + "/" + name + ".patch" for name in manifest["variants"] if name != "V00"}
    require(paths and set(paths.values()) ==
            {p.relative_to(root).as_posix() for p in (root / VARIANTS).glob("*.patch")},
            "patch set differs")
    require(set(rebased) <= paths.keys() and len(rebased) == len(set(rebased)),
            "unknown or repeated --rebased variant")
    tracked = git(root, "diff", "--ignore-submodules=none", "--no-renames", "--name-only", "-z", rev, "--")
    changed = set(tracked.decode().split("\0"))
    changed.update(git(root, "ls-files", "--others", "--exclude-standard", "-z").decode().split("\0"))
    allowed = {"", SOURCE, MIRROR, MANIFEST, *paths.values()}
    if not sync and LOCK in changed:
        check_refresh(previous, read, changed, base_lock, new)
        allowed.update((LOCK, FIDELITY, CLAIMS))
    require(changed <= allowed, "unrelated changes in tree")
    expected = {MIRROR: new}
    hashes = {"V00": sha(new)}
    failures = []
    for name, path in sorted(paths.items()):
        patch = previous(path)
        require(sha(apply_diff(old, patch)) == manifest["variants"][name], name + ": base mismatch")
        try:
            manual = read(path) if name in rebased else None
            expected[path] = checked_patch(patch, old, new, manual)
            hashes[name] = sha(apply_diff(new, expected[path]))
        except ValueError as exc:
            failures.append(f"{name}: {exc}")
    require(not failures, "variant proof failed: " + ", ".join(failures))
    require(manifest["variants"]["V00"] == sha(old), "base hash mismatch")
    manifest.update(original_sha256=sha(new), variants=hashes)
    expected[MANIFEST] = (json.dumps(manifest, indent=2) + "\n").encode()
    pending = {}
    for path, data in expected.items():
        current = read(path)
        if current != data:
            require(sync and current == previous(path), path + ": not synchronized or edited separately")
            pending[root / path] = data
    for dest, data in pending.items():
        REPLAY["write_atomic"](dest, data, 0o644)
    if rebased:
        print("Required replay with V00 on all ten configurations: --variants", *sorted(rebased))
    print(f"{rev}: spelling verified for V00 and {len(paths)} variants, {len(pending)} files synchronized")


def test_checkout(root, diff):
    """Exercise the repository guards with a tiny qualified tree and one variant."""
    from contextlib import redirect_stdout
    from io import StringIO

    def put(path, data):
        dest = root / path
        dest.parent.mkdir(parents=True, exist_ok=True)
        dest.write_bytes(data if isinstance(data, bytes) else (json.dumps(data, indent=2) + "\n").encode())

    def commit():
        git(root, "add", ".")
        git(root, "-c", "user.name=Test", "-c", "user.email=test@example.invalid", "commit", "-qm", "fixture")
        return git(root, "rev-parse", "HEAD").decode().strip()

    def run(*rebased, sync=False):
        with redirect_stdout(StringIO()) as out:
            check(base, sync, rebased, root=root)
        return out.getvalue()

    def refuse(reason, *rebased, sync=False):
        try:
            run(*rebased, sync=sync)
        except ValueError as exc:
            if reason in str(exc):
                return
            raise
        raise AssertionError("missing rejection: " + reason)

    git(root, "init", "-q", "--template=")
    old = b"x;\n"
    new = b"// title\n" + old
    patch = VARIANTS + "/V01.patch"
    lock = dict(source=SOURCE, tier="full", source_digest=sha(old), last_full_qualification={"tier": "full"},
                checker_digest=sha(b"checker"), expected_digest=sha(b"expected"), source_digest_mode="bytes")
    manifest = dict(schema=1, source=SOURCE, original_sha256=sha(old),
                    variants={"V00": sha(old), "V01": sha(b"y;\n")})
    put(SOURCE, old)
    put(MIRROR, old)
    put(patch, diff)
    put(LOCK, dict(lock, source_digest=sha(new)))
    put(MANIFEST, manifest)
    base = commit()
    refuse("base source lock mismatch")
    put(LOCK, lock)
    put(MIRROR, new)
    base = commit()
    refuse("base V00 mismatch")
    put(MIRROR, old)
    put(MANIFEST, dict(manifest, original_sha256=sha(new)))
    base = commit()
    refuse("base V00 mismatch")
    for name, reason in (("V00", "base hash mismatch"), ("V01", "V01: base mismatch")):
        put(MANIFEST, dict(manifest, variants={**manifest["variants"], name: sha(new)}))
        base = commit()
        refuse(reason)
    put(MANIFEST, manifest)

    def evidence(source, fault=None):
        lines = (root / MANIFEST).read_bytes().splitlines(keepends=True)
        pointer = dict(path=MANIFEST, lines="5-6", digest=sha(b"".join(lines[4:6]))[:16])
        # A second claim can cite stable lines of the same manifest.
        other = dict(path=MANIFEST, lines="2-3", digest=sha(b"".join(lines[1:3]))[:16])
        pointers = [pointer]
        if fault == "zero":
            # Keep the digest update visible, but remove the manifest reference.
            pointer["path"] = MIRROR
        elif fault == "start0":
            pointer["lines"] = "0-6"
        elif fault == "reversed":
            pointer["lines"] = "6-5"
        elif fault == "ambiguous":
            # The extra pointer has a different, unchanged digest.
            pointers.append(other)
        elif fault == "range":
            # Slicing past EOF would otherwise reproduce the expected digest.
            pointer.update(lines=f"5-{len(lines) + 1}", digest=sha(b"".join(lines[4:]))[:16])
        elif fault == "digest":
            # Keep the expected replacement unique, but in the wrong claim.
            pointers = [dict(pointer, digest=sha(b"stale")[:16])]
            other = pointer
        put(CLAIMS, {"claims": [{"id": "PB-0123", "pointers": pointers},
                                {"id": "PB-0124", "pointers": [other]}]})
        put(FIDELITY, b"<!--g:source-digest-->`" + sha(source).encode() + b"`<!--/g-->\n")

    # Prepare independent baseline errors for the post-refresh checks.
    def duplicate_pointer():
        record = json.loads((root / CLAIMS).read_bytes())
        record["claims"].append(dict(record["claims"][0], id="PB-0125"))
        put(CLAIMS, record)

    put(".gitmodules", b'[submodule "sample"]\n    path = dependency\n    url = ./dependency\n')
    put("tracked", old)
    evidence(old)
    put(LOCK, dict(lock, source="another.cpp"))
    wrong_source = commit()
    put(LOCK, lock)
    put(FIDELITY, (root / FIDELITY).read_bytes() * 2)
    two_markers = commit()
    evidence(old)
    duplicate_pointer()
    two_pointers = commit()
    invalid = {}
    for fault, reason in (("zero", "missing or ambiguous manifest pointer"),
                          ("ambiguous", "missing or ambiguous manifest pointer"),
                          ("start0", "invalid manifest pointer"),
                          ("reversed", "invalid manifest pointer"),
                          ("range", "invalid manifest pointer"),
                          ("digest", "base manifest pointer mismatch")):
        evidence(old, fault)
        invalid[fault] = (commit(), reason)
    evidence(old)
    base = commit()
    run()
    for path, reason in (("untracked", "unrelated changes"), (VARIANTS + "/V02.patch", "patch set differs")):
        put(path, diff)
        refuse(reason, sync=True)
        (root / path).unlink()
    put(CLAIMS, b"{}\n")
    refuse("unrelated changes")
    evidence(old)
    put(SOURCE, b"z;\n")
    refuse("non-comment spelling changed", sync=True)
    put(SOURCE, b"x; // context\n")
    put(patch, diff.replace(b"-x;", b"-x; // context"))
    refuse("missing context", sync=True)
    require("--variants V01" in run("V01", sync=True), "manual repair omitted from replay list")
    run("V01")
    for path in (MIRROR, MANIFEST, patch):
        put(path, git(root, "show", base + ":" + path))
    put(SOURCE, new)
    refuse("unknown or repeated", "V02")
    refuse("unknown or repeated", "V01", "V01")
    refuse("unnecessary manual rebase", "V01")
    refuse("not synchronized")
    put(patch, diff.replace(b"+y;", b"+z;"))
    refuse("edited separately", sync=True)
    require((root / MIRROR).read_bytes() == old, "failed sync wrote the mirror")
    put(patch, diff)
    require("3 files synchronized" in run(sync=True), "initial sync")
    require("0 files synchronized" in run(sync=True), "sync not idempotent")
    run()

    # Simulate the runner and evidence tools, first locally and then at a
    # committed candidate. The reference stays at the qualified commit.
    quick = dict(lock, tier="quick", source_digest=sha(new), assessment="Comments only", date="2026-01-01",
                 python="3.9", configuration_count=1, outcome_summary={"pass": 1})
    put(LOCK, quick)
    run()
    refuse("unrelated changes", sync=True)
    evidence(new)
    run()
    put("tracked", new)
    refuse("unrelated changes")
    put("tracked", old)
    for key in ("checker_digest", "expected_digest", "source", "source_digest_mode", "extra"):
        put(LOCK, {**quick, key: "changed"})
        refuse("protected fields")
    put(LOCK, quick)

    qualified = base
    base = wrong_source
    # Match the base field so the protected-field check cannot mask this case.
    put(LOCK, dict(quick, source="another.cpp"))
    refuse("base source lock mismatch")
    put(LOCK, quick)
    # Duplicate the derived bytes on both sides so a blind replace would pass.
    base = two_markers
    put(FIDELITY, (root / FIDELITY).read_bytes() * 2)
    refuse("derived digest update")
    evidence(new)
    base = two_pointers
    duplicate_pointer()
    refuse("derived digest update")
    for fault, (base, reason) in invalid.items():
        evidence(new, fault)
        refuse(reason)
    evidence(new)
    base = qualified
    run()
    commit()
    run()

    # A staged gitlink needs neither a checkout nor a network connection.
    (root / "dependency").mkdir()
    git(root, "update-index", "--add", "--cacheinfo", "160000", base, "dependency")
    git(root, "config", "diff.ignoreSubmodules", "all")
    refuse("unrelated changes")
    git(root, "config", "--unset", "diff.ignoreSubmodules")
    git(root, "config", "submodule.sample.ignore", "all")
    refuse("unrelated changes")
    git(root, "update-index", "--force-remove", "dependency")
    run()
    put(LOCK, dict(quick, source_digest=sha(old)))
    refuse("assessed quick lock")
    put(LOCK, dict(quick, tier="full"))
    refuse("assessed quick lock")
    put(LOCK, dict(quick, assessment=""))
    refuse("assessed quick lock")
    put(LOCK, dict(quick, last_full_qualification={}))
    refuse("protected fields")
    put(LOCK, quick)
    for path in (CLAIMS, FIDELITY):
        put(path, (root / path).read_bytes() + b"\n")
        refuse("derived digest update")
        evidence(new)
    put(SOURCE, b"// title\nz;\n")
    refuse("non-comment spelling changed")

    # A clean gitlink with only an untracked file in its checkout distinguishes
    # --ignore-submodules=none from both dirty and untracked.
    put(SOURCE, new)
    dependency = root / "dependency"
    git(dependency, "init", "-q", "--template=")
    git(dependency, "-c", "user.name=Test", "-c", "user.email=test@example.invalid",
        "commit", "--allow-empty", "-qm", "dependency")
    head = git(dependency, "rev-parse", "HEAD").decode().strip()
    git(root, "update-index", "--add", "--cacheinfo", "160000", head, "dependency")
    base = commit()
    run()
    put("dependency/untracked", new)
    refuse("unrelated changes")
    (dependency / "untracked").unlink()
    run()


def self_test():
    import os
    import tempfile
    from unittest.mock import patch

    def reject(fn, *args):
        try:
            fn(*args)
        except ValueError:
            return
        raise AssertionError("negative control passed")

    program = b'#include <thread>\nint a; // original\nchar c = \'/\';\n"//\\"/*";\n'
    prove(program, b"// title\n" + program.replace(b"original", b"new").replace(b"int ", b"int/**/"))
    prove(b"int a;\n", b"/*a\n*/\nint a;\n")
    for old, new in ((b"a;", b"b;"), (b"thread", b"atomic"), (b"//\\\"", b"/*\\\""),
                     (b"'/'", b"'x'"), (b"int ", b"int"), (b"#include", b"#define")):
        reject(prove, program, program.replace(old, new))
    reject(prove, b"#include <mutex>\n#include <new>\n",
           b"#include <mutex>/*\n*/#include <new>\n")
    reject(prove, b"#endif\nx;\n", b"#endif/*\n*/x;\n")
    prove(b"#include <mutex>\n", b"/*multi\nline*/\n#include <mutex>\n")
    reject(prove, b"x + +y;\n", b"x ++y;\n")
    reject(prove, b"x/**/y;\n", b"xy;\n")
    spelling(b"static_assert(true); // assert(x)\n")
    for data in (b"//x\\ \nx;\n", b"//x??/\nx;\n", b'R"(x)"\n', b'u8R"(x)"\n', b"L'x'\n", b"/*\n",
                 b"#include <a//b>\n", b"%:line 1\n", b"__LINE__\n", b"1'000\n", b"__builtin_LINE()\n",
                 b"__builtin_COLUMN()\n", b"std::source_location::current()\n", b"assert(x);\n", b"_ASSERTE(x);\n"):
        reject(spelling, data)
    src = SOURCE.encode()
    diff = b"--- a/" + src + b"\n+++ b/" + src + b"\n@@ -1 +1 @@\n-x;\n+y;\n"
    require(shifted(diff, b"x;\n", b"// title\nx;\n") ==
            diff.replace(b"-1 +1", b"-2 +2"), "wrong offset")
    reject(shifted, diff, b"x;\n", b"x;\nx;\n")
    reject(shifted, diff, b"x;\n", b"x; // context\n")
    change = b"x; // context\n"
    replacement = diff.replace(b"-x;\n", b"-" + change)
    require(checked_patch(diff, b"x;\n", change, replacement) == replacement, "manual rebase")
    reject(checked_patch, diff, b"x;\n", change, None)
    reject(checked_patch, diff, b"x;\n", change, replacement.replace(b"+y", b"+z"))
    reject(checked_patch, diff, b"x;\n", b"x;\n", diff)
    reject(checked_patch, diff, b"x;\n", b"x;\nx;\n", diff)
    # Never inherit an outer checkout's index, worktree or Git configuration.
    env = {k: v for k, v in os.environ.items() if not k.startswith("GIT_")}
    env.update(GIT_CONFIG_GLOBAL=os.devnull, GIT_CONFIG_NOSYSTEM="1")
    with tempfile.TemporaryDirectory() as tmp, patch.dict(os.environ, env, clear=True):
        test_checkout(Path(tmp), diff)
    print("parallel backend comment checks passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--base", help="qualified Git commit before the edit, also used to recheck after refresh")
    action.add_argument("--self-test", action="store_true")
    parser.add_argument("--sync-variants", action="store_true",
                        help="update V00, exact offsets and hashes after proof, before lock refresh")
    parser.add_argument("--rebased", action="append", default=[], metavar="ID",
                        help="check a manually rebased patch, requiring targeted replay (repeatable)")
    args = parser.parse_args()
    try:
        if args.self_test:
            require(not args.sync_variants and not args.rebased, "variant options require --base")
            self_test()
        else:
            check(args.base, args.sync_variants, args.rebased)
    except (ValueError, KeyError, OSError, subprocess.CalledProcessError) as error:
        sys.exit(f"comment shortcut unavailable: {error}")
